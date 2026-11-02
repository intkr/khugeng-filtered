# 세션별 상태 관리 (sliding window, 현재 Intent, goal_epoch, 마지막 sequence)
# 모든 상태는 메모리에만 보관한다.

from . import features
from .lostness import LostnessEngine
from .schemas import TelemetryFrame, IntentOut, LostnessOut, TickResponse, IntentState, GoalChanged


class Session:
    def __init__(self, session_id: str):
        self.session_id = session_id
        self.window: list[TelemetryFrame] = []       # 최근 window_sec 이내 frame
        self.last_sequence = -1
        self.mode = "EXPLORING"
        self.goal_id: str | None = None
        self.goal_epoch = 0
        self.detour = False                          # INTENTIONAL_DETOUR: COMMITTED 유지, C만 끔
        self.last_response: TickResponse | None = None
        self.last_external_sequence = -1             # external 모드에서 마지막으로 반영한 based_on_sequence
        self.lostness = LostnessEngine(session_id)
        self.goal_ctx = features.GoalContext()       # Goal 시작 시점 (window 밖에서 유지)
        self._intent_src = None                      # main이 넘긴 공유 predictor
        self._intent_model = None                    # 이 세션 전용 인스턴스 (규칙 기반의 디바운스 상태 보관)

    def intent(self) -> IntentOut:
        return IntentOut(mode=self.mode, goal_id=self.goal_id, goal_epoch=self.goal_epoch)

    def add(self, frame: TelemetryFrame):
        self.last_sequence = frame.sequence
        self.window = features.recent(self.window + [frame])

    def current_features(self) -> dict[str, float]:
        """현재 window·Goal 기준 B 피처. 오프라인 preprocess_features와 같은 순서로 GoalContext를 갱신한다."""
        if self.window:
            self.goal_ctx.update(self.window[-1], self.goal_id)
        return features.compute_features(self.window, self.goal_id, self.goal_ctx)

    # ---- B: model 모드 ----
    def update_intent(self, predictor) -> IntentOut:
        if predictor is not self._intent_src:        # 상태가 있는 predictor는 세션마다 따로 (RF는 그대로 공유)
            self._intent_src = predictor
            for_session = getattr(predictor, "for_session", None)
            self._intent_model = for_session() if for_session else predictor
        label = self._intent_model.predict(self.current_features())
        if label == "GOAL_PROGRESS":
            self.detour = False
            candidate = features.candidate_goal(self.window)
            if candidate is not None and candidate != self.goal_id:
                self.change_goal(candidate)
        elif label == "INTENTIONAL_DETOUR":
            self.detour = self.goal_id is not None   # Goal이 없으면 그대로 EXPLORING
        else:
            raise ValueError(f"알 수 없는 Intent 라벨: {label!r}")
        return self.intent()

    # ---- Goal 변경: model / external 공통 경로 ----
    def change_goal(self, goal_id: str | None, epoch: int | None = None):
        self.goal_epoch = epoch if epoch is not None else self.goal_epoch + 1
        self.goal_id = goal_id
        self.mode = "COMMITTED" if goal_id else "EXPLORING"
        self.detour = False
        if (reset := getattr(self._intent_model, "reset", None)) is not None:
            reset()                                  # 규칙 기반 디바운스 카운터 초기화
        self.window = self.window[-1:]               # 기존 window 폐기, 현재 frame부터 다시 쌓음
        self.goal_ctx.reset()                        # Goal 시작 시점도 window와 같은 frame부터
        if self.window:
            self.goal_ctx.update(self.window[-1], goal_id)
        # LostScore 초기화 + grace 시작은 lostness 라이브러리가 goal_epoch 변화를 보고 직접 처리

    # ---- B: external 모드 주입 ----
    def _is_stale(self, based_on_sequence: int, goal_epoch: int) -> bool:
        return based_on_sequence < self.last_external_sequence or goal_epoch < self.goal_epoch

    def apply_intent_state(self, msg: IntentState) -> bool:
        if self._is_stale(msg.based_on_sequence, msg.goal_epoch):
            return False
        self.last_external_sequence = msg.based_on_sequence
        if msg.mode == "EXPLORING":
            self.mode, self.goal_id = "EXPLORING", None
        elif msg.goal_id != self.goal_id:
            self.change_goal(msg.goal_id,
                             msg.goal_epoch if msg.goal_epoch > self.goal_epoch else None)
        else:
            self.mode = "COMMITTED"
        return True

    def apply_goal_changed(self, msg: GoalChanged) -> bool:
        if self._is_stale(msg.based_on_sequence, msg.goal_epoch) or msg.goal_epoch == self.goal_epoch:
            return False
        self.last_external_sequence = msg.based_on_sequence
        self.change_goal(msg.new_goal_id, msg.goal_epoch)
        return True

    # ---- 응답 ----
    def make_response(self, sequence: int, intent: IntentOut, lost: LostnessOut) -> TickResponse:
        self.last_response = TickResponse(accepted=True, sequence=sequence, intent=intent, lostness=lost)
        return self.last_response

    def debug_state(self) -> dict:
        return {
            "session_id": self.session_id,
            "last_sequence": self.last_sequence,
            "intent": self.intent().model_dump(),
            "detour": self.detour,
            "window_frames": len(self.window),
            "window_span_sec": self.window[-1].timestamp - self.window[0].timestamp if self.window else 0.0,
            "last_response": self.last_response.model_dump() if self.last_response else None,
        }


class SessionStore:
    def __init__(self):
        self._sessions: dict[str, Session] = {}

    def get(self, session_id: str) -> Session:
        if session_id not in self._sessions:
            self._sessions[session_id] = Session(session_id)
        return self._sessions[session_id]

    def find(self, session_id: str) -> Session | None:
        return self._sessions.get(session_id)

    def reset(self, session_id: str):
        s = self._sessions.pop(session_id, None)
        if s is not None:
            s.lostness.close()

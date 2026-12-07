# 세션별 상태 관리 (sliding window, 현재 Intent, goal_epoch, 마지막 sequence)
# mode: COMMITTED = Goal을 향해 진행 중, EXPLORING = Goal 없음 또는 의도적 배회.
# goal_id는 배회(EXPLORING) 중에도 유지하는 기준 Goal이다. 피처(other_poi_approach_rate 등)가
# 이 Goal을 기준으로 계산되므로, 지우면 배회 대상 POI가 candidate_goal이 되어 Goal을 빼앗는다.
# 외부(응답, Lostness 라이브러리)에는 EXPLORING이면 goal_id=None으로 내보낸다.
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
        self.last_response: TickResponse | None = None
        self.last_external_sequence = -1             # external 모드에서 마지막으로 반영한 based_on_sequence
        self.lostness = LostnessEngine(session_id)
        self.goal_ctx = features.GoalContext()       # Goal 시작 시점 (window 밖에서 유지)
        self._intent_src = None                      # main이 넘긴 공유 predictor
        self._intent_model = None                    # 이 세션 전용 인스턴스 (규칙 기반의 디바운스 상태 보관)

    def intent(self) -> IntentOut:
        goal_id = self.goal_id if self.mode == "COMMITTED" else None
        return IntentOut(mode=self.mode, goal_id=goal_id, goal_epoch=self.goal_epoch)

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
        now = self.window[-1].timestamp if self.window else 0.0
        goal_dist = features._goal_dist(self.window[-1], self.goal_id) if (self.window and self.goal_id) else None
        nearest = features.nearest_poi_nav_distance(self.window[-1]) if self.window else None
        mode = self._intent_model.predict(self.current_features(), now=now, goal_distance_cm=goal_dist,
                                          nearest_poi_nav_distance_cm=nearest)
        if mode not in ("COMMITTED", "EXPLORING"):
            raise ValueError(f"알 수 없는 Intent 라벨: {mode!r}")
        # Goal은 추적 중인 퀘스트의 objective가 정한다 (candidate_goal은 쓰지 않는다).
        tracked = (self.window[-1].current_objective_id or None) if self.window else None
        if tracked != self.goal_id:
            self.change_goal(tracked)                # 목표가 바뀌었거나 처음 정해짐 (epoch 증가, window 재시작)
        if self.goal_id is None:
            self.mode = "EXPLORING"                  # 추적 퀘스트가 없으면 목표 없음
        elif mode == "COMMITTED":
            self.mode = "COMMITTED"                  # 배회 후 같은 Goal로 복귀도 여기 (Lostness는 grace부터 재시작)
        else:
            self.mode = "EXPLORING"                  # 기준 Goal은 유지
        return self.intent()

    # ---- Goal 변경: model / external 공통 경로 ----
    def change_goal(self, goal_id: str | None, epoch: int | None = None):
        self.goal_epoch = epoch if epoch is not None else self.goal_epoch + 1
        self.goal_id = goal_id
        self.mode = "COMMITTED" if goal_id else "EXPLORING"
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
            "reference_goal_id": self.goal_id,        # EXPLORING 중에도 유지되는 기준 Goal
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

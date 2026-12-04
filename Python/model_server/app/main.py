# 엔드포인트 정의, B·C 호출 순서 조립

import os
from fastapi import FastAPI, HTTPException
from .schemas import TelemetryFrame, TickResponse, IntentState, GoalChanged, IntentAck
from .session import SessionStore
from .predictor import IntentPredictor
from .rule_predictor import RuleBasedPredictor, load_rule_config
from .hybrid_predictor import HybridPredictor


def _check_choice(name: str, value: str, choices: tuple[str, ...]) -> str:
    if value not in choices:
        raise ValueError(f"{name}는 {' 또는 '.join(choices)}이어야 합니다: {value!r}")
    return value


def make_predictor(source: str, model: str):
    """external이면 INTENT_MODEL과 무관하게 None (기존 동작)."""
    if source != "model":
        return None
    if model == "rule":
        return RuleBasedPredictor()
    if model == "hybrid":
        return HybridPredictor(IntentPredictor(), config=load_rule_config())
    return IntentPredictor()


INTENT_SOURCE = _check_choice("INTENT_SOURCE", os.getenv("INTENT_SOURCE", "model"), ("model", "external"))
INTENT_MODEL = _check_choice("INTENT_MODEL", os.getenv("INTENT_MODEL", "hybrid"), ("rf", "rule", "hybrid"))

app = FastAPI()
store = SessionStore()                                 # 서버가 켜져 있는 동안 메모리에 유지
predictor = make_predictor(INTENT_SOURCE, INTENT_MODEL)   # 시작 시 1회 로드

@app.get("/health")
def health():
    return {"status": "ok"}

@app.post("/v1/telemetry", response_model=TickResponse)
def telemetry(frame: TelemetryFrame):
    s = store.get(frame.session_id)
    if frame.sequence <= s.last_sequence:          # 중복·지연 frame 무시
        return s.last_response.model_copy(update={"accepted": False})
    s.add(frame)
    intent = s.update_intent(predictor) if INTENT_SOURCE == "model" else s.intent()   # B
    lost = s.lostness.update(frame, intent)                                           # C
    return s.make_response(frame.sequence, intent, lost)

def _require_external():
    if INTENT_SOURCE != "external":
        raise HTTPException(409, "INTENT_SOURCE=external 모드에서만 사용할 수 있습니다")

@app.post("/v1/intent/state", response_model=IntentAck)
def intent_state(msg: IntentState):
    _require_external()
    s = store.get(msg.session_id)
    return IntentAck(accepted=s.apply_intent_state(msg), intent=s.intent())

@app.post("/v1/intent/goal-changed", response_model=IntentAck)
def goal_changed(msg: GoalChanged):
    _require_external()
    s = store.get(msg.session_id)
    return IntentAck(accepted=s.apply_goal_changed(msg), intent=s.intent())

@app.get("/v1/state/{session_id}")
def state(session_id: str):
    s = store.find(session_id)
    if s is None:
        raise HTTPException(404, f"세션 없음: {session_id}")
    return s.debug_state()

@app.post("/v1/session/{session_id}/reset")
def reset(session_id: str):
    store.reset(session_id)
    return {"reset": True}

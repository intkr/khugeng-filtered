# TelemetryFrame, TickResponse 등 요청·응답 데이터 형식을 정의
# 단위: 거리·위치 cm, 속도 cm/s, 각도 degree, 시간 s

from typing import Literal
from pydantic import BaseModel, ConfigDict, Field

Mode = Literal["EXPLORING", "COMMITTED"]

class Request(BaseModel):
    # 정의되지 않은 필드(예: 구버전 speed_cm_s)가 오면 422로 거부
    model_config = ConfigDict(extra="forbid")

class Vec3(Request):
    x: float; y: float; z: float

# ---- Unreal → Python : POST /v1/telemetry ----
class TelemetryFrame(Request):
    session_id: str
    sequence: int = Field(ge=0)              # 세션 내 단조 증가
    timestamp: float = Field(ge=0.0)         # 게임 시간 (s)
    position: Vec3
    velocity_cm_s: Vec3
    camera_yaw: float
    camera_pitch: float
    region_id: str
    poi_nav_distance_cm: dict[str, float]    # POI id → NavMesh 경로 거리

# ---- 개발 도구 → Python : /v1/intent/* (INTENT_SOURCE=external 전용) ----
class IntentState(Request):
    session_id: str
    based_on_sequence: int = Field(ge=0)
    timestamp: float = Field(ge=0.0)
    mode: Mode
    goal_id: str | None = None               # EXPLORING이면 null
    goal_epoch: int = Field(ge=0)

class GoalChanged(Request):
    session_id: str
    based_on_sequence: int = Field(ge=0)
    timestamp: float = Field(ge=0.0)
    old_goal_id: str | None = None           # 첫 Goal 확정이면 null
    new_goal_id: str
    goal_epoch: int = Field(ge=1)

# ---- Python → Unreal : TickResponse ----
class IntentOut(BaseModel):
    mode: Mode
    goal_id: str | None
    goal_epoch: int

class LostnessOut(BaseModel):
    enabled: bool
    goal_id: str | None
    goal_epoch: int
    lost_score: float = 0.0
    is_lost: bool = False
    in_grace_period: bool = False
    reason: str | None = None                # "exploring" | "detour" | "grace_period" | "warming_up" | "evaluated"

class TickResponse(BaseModel):
    accepted: bool
    sequence: int
    intent: IntentOut
    lostness: LostnessOut

class IntentAck(BaseModel):
    accepted: bool                           # 오래된 주입이면 false
    intent: IntentOut

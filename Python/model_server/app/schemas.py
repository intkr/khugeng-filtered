# TelemetryFrame, TickResponse 등 요청·응답 데이터 형식을 정의
# 단위: 거리·위치 cm, 속도 cm/s, 각도 degree, 시간 s

from typing import Literal
from pydantic import BaseModel, ConfigDict, Field, model_validator

Mode = Literal["EXPLORING", "COMMITTED"]

class Request(BaseModel):
    # 정의되지 않은 필드는 422로 거부. v2 기록 메타데이터는 명시적으로 허용.
    model_config = ConfigDict(extra="forbid")

class Vec3(Request):
    x: float; y: float; z: float

# ---- Unreal → Python : POST /v1/telemetry ----
class TelemetryFrame(Request):
    @model_validator(mode="after")
    def require_v2_for_scalar_speed(self):
        # Validate after field parsing so malformed version values produce 422,
        # not an exception from comparing an unparsed string to an integer.
        if self.schema_version < 2 and "speed_cm_s" in self.model_fields_set:
            raise ValueError("speed_cm_s metadata requires schema_version=2")
        return self

    session_id: str
    sequence: int = Field(ge=0)              # 세션 내 단조 증가
    timestamp: float = Field(ge=0.0)         # v2: CSV와 동일한 기록 세션 경과 시간 (s); v1 테스트: 게임 시간
    position: Vec3
    velocity_cm_s: Vec3
    camera_yaw: float
    camera_pitch: float
    poi_nav_distance_cm: dict[str, float]    # POI id → NavMesh 경로 거리

    # v2 metadata: persisted for alignment/annotation only. Do not use participant labels
    # or assigned conditions as model inputs (ground-truth leakage).
    schema_version: Literal[1, 2] = 1
    timestamp_utc: str = ""
    session_elapsed_seconds: float | None = None
    world_elapsed_seconds: float | None = None
    speed_cm_s: float | None = None
    horizontal_speed_cm_s: float | None = None
    camera_roll: float = 0.0
    objective_distance_cm: float = -1.0
    nav_path_distance_cm: float = -1.0
    nav_path_status: str = "unspecified"
    nav_query_age_seconds: float = -1.0
    nav_goal_cm: Vec3 | None = None
    current_quest_id: str = ""
    current_quest: str = ""
    current_objective_id: str = ""
    current_objective_name: str = ""
    quest_completed: bool = False
    total_distance_cm: float = 0.0
    region_id: str = ""
    scenario_id: str = ""
    scenario_condition: str = ""
    scenario_step_index: int = -1
    scenario_phase: str = ""
    self_reported_lost: bool = False
    lost_segment_id: int = 0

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

from enum import Enum
from typing import Optional

from pydantic import BaseModel, ConfigDict, Field, model_validator


class StrictModel(BaseModel):
    model_config = ConfigDict(extra="forbid")


class Vec3(StrictModel):
    x: float
    y: float
    z: float


class IntentMode(str, Enum):
    EXPLORING = "EXPLORING"
    COMMITTED = "COMMITTED"


# ----------------------------
# A -> Python
# ----------------------------

class TelemetryFrame(StrictModel):
    session_id: str

    # 반드시 단조 증가
    sequence: int = Field(ge=0)

    # 게임 내부 시간(second)
    timestamp: float = Field(ge=0.0)

    position: Vec3

    # Unreal 기준 cm/s
    speed_cm_s: float = Field(ge=0.0)

    camera_yaw: float
    camera_pitch: float

    region_id: str

    # POI가 3~4개라고 가정하고
    # A가 NavMesh distance를 모두 제공
    #
    # 예:
    # {
    #   "Tower": 1830.0,
    #   "Ruins": 2420.0
    # }
    poi_nav_distance_cm: dict[str, float]


# ----------------------------
# B -> C
# ----------------------------

class IntentState(StrictModel):
    session_id: str

    # B가 어느 Telemetry sequence까지 보고
    # 이 결과를 냈는지
    based_on_sequence: int = Field(ge=-1)

    timestamp: float = Field(ge=0.0)

    mode: IntentMode

    goal_id: Optional[str] = None

    # 목표가 확정/변경될 때 증가
    goal_epoch: int = Field(ge=0)

    @model_validator(mode="after")
    def validate_goal(self):
        if self.mode == IntentMode.COMMITTED and not self.goal_id:
            raise ValueError(
                "COMMITTED 상태에서는 goal_id가 필요합니다."
            )

        if self.mode == IntentMode.EXPLORING and self.goal_id is not None:
            raise ValueError(
                "EXPLORING 상태에서는 goal_id가 없어야 합니다."
            )

        return self


class GoalChangedEvent(StrictModel):
    session_id: str

    based_on_sequence: int = Field(ge=0)

    timestamp: float = Field(ge=0.0)

    old_goal_id: Optional[str]
    new_goal_id: str

    goal_epoch: int = Field(ge=1)


# ----------------------------
# C 내부 Feature
# ----------------------------

class LostnessFeatures(StrictModel):
    window_seconds: float

    progress_rate_cm_s: float
    progress_failure: float

    revisit_count: int
    revisit_score: float

    backtracking_score: float

    hesitation_ratio: float

    camera_scan_score: float

    no_progress_duration_s: float


# ----------------------------
# C -> D / Unreal
# ----------------------------

class LostnessResult(StrictModel):
    enabled: bool

    goal_id: Optional[str]
    goal_epoch: int

    lost_score: float
    is_lost: bool

    in_grace_period: bool

    reason: str

    features: Optional[LostnessFeatures] = None


class TickResponse(StrictModel):
    accepted: bool

    sequence: int

    intent: IntentState

    lostness: LostnessResult


class IntentUpdateAck(StrictModel):
    accepted: bool
    current: IntentState


class RuntimeStateResponse(StrictModel):
    session_id: str

    last_telemetry_sequence: int

    intent: IntentState

    lostness: Optional[LostnessResult]
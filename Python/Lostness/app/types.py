# lostness/types.py

from __future__ import annotations

from dataclasses import asdict, dataclass
from enum import Enum


class IntentMode(str, Enum):
    EXPLORING = "EXPLORING"
    COMMITTED = "COMMITTED"


@dataclass(frozen=True)
class Vec3:
    x: float
    y: float
    z: float


@dataclass(frozen=True)
class TelemetryFrame:
    """
    A -> C 입력 계약.

    단위:
        position        : cm
        velocity_cm_s   : cm/s
        camera_*        : degree
        poi distance    : cm
    """

    session_id: str
    sequence: int
    timestamp: float

    position: Vec3
    velocity_cm_s: Vec3

    camera_yaw: float
    camera_pitch: float

    region_id: str | None

    poi_nav_distance_cm: dict[str, float]


@dataclass(frozen=True)
class IntentState:
    """
    B -> C 입력 계약.

    B가 확정한 Intent를 C는 그대로 신뢰한다.
    goal_epoch 역시 B가 관리.
    """

    session_id: str

    based_on_sequence: int
    timestamp: float

    mode: IntentMode

    goal_id: str | None
    goal_epoch: int

    def __post_init__(self) -> None:
        if self.mode == IntentMode.COMMITTED and self.goal_id is None:
            raise ValueError(
                "COMMITTED IntentState requires goal_id."
            )

        if self.mode == IntentMode.EXPLORING and self.goal_id is not None:
            raise ValueError(
                "EXPLORING IntentState must not have goal_id."
            )


@dataclass(frozen=True)
class LostnessResult:
    """
    C -> 외부 출력 계약.

    최종 HTTP Response의 lostness 필드에 들어갈 값.
    """

    enabled: bool

    goal_id: str | None
    goal_epoch: int

    lost_score: float
    is_lost: bool

    in_grace_period: bool

    def to_dict(self) -> dict:
        return asdict(self)
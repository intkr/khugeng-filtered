from dataclasses import dataclass, field
from enum import Enum


class AlgorithmType(str, Enum):
    GOAL_PROGRESS = "goal_progress"
    MOCK_WEIGHTED = "mock_weighted"
    RANDOM_FOREST = "random_forest"


# ============================================================
# 현재 사용할 알고리즘
# 이것만 바꾸면 됨
ALGORITHM = AlgorithmType.GOAL_PROGRESS
# ============================================================

# ============================================================
# 각 알고리즘 별 세부 설정

@dataclass(frozen=True)
class MockWeightedConfig:
    # Window
    window_seconds: float = 20.0
    minimum_window_seconds: float = 6.0
    grace_seconds: float = 5.0

    # Analysis
    stop_speed_cm_s: float = 10.0
    good_progress_cm_s: float = 100.0
    progress_step_epsilon_cm: float = 25.0

    revisit_full_count: int = 3
    camera_scan_full_deg: float = 720.0

    # Weight
    weight_progress_failure: float = 0.35
    weight_revisit: float = 0.20
    weight_backtracking: float = 0.20
    weight_hesitation: float = 0.15
    weight_camera_scan: float = 0.10

    # Decision
    lost_threshold: float = 0.65


@dataclass(frozen=True)
class RandomForestConfig:
    model_path: str = "models/lostness_rf.joblib"
    probability_threshold: float = 0.65
    window_seconds: float = 20.0


# ============================================================
@dataclass(frozen=True)
class LostnessConfig:
    # 여기서 현재 사용할 알고리즘을 선택
    algorithm: AlgorithmType = ALGORITHM

    # 각 알고리즘 설정값
    mock_weighted: MockWeightedConfig = field(
        default_factory=MockWeightedConfig
    )

    random_forest: RandomForestConfig = field(
        default_factory=RandomForestConfig
    )

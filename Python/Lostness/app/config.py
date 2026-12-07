from dataclasses import dataclass, field
from enum import Enum


class AlgorithmType(str, Enum):
    GOAL_PROGRESS = "goal_progress"
    MOCK_WEIGHTED = "mock_weighted"
    RANDOM_FOREST = "random_forest"
    HYBRID = "hybrid"
    DYNAMIC_WEIGHTED = "dynamic_weighted"
    HYBRID_ACCUMULATED = "hybrid_accumulated"
    HYBRID_POWER = "hybrid_power"
    LEARNED_WEIGHTED = "learned_weighted"
    LEARNED_CLASSIFIER = "learned_classifier"
    LOGISTIC = "logistic"
    LEARNED_TEMPORAL = "learned_temporal"


# ============================================================
# 현재 사용할 알고리즘
# 이것만 바꾸면 됨
ALGORITHM = AlgorithmType.HYBRID_ACCUMULATED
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
    model_path: str = "models/lostness_random_forest.joblib"
    probability_threshold: float = 0.65
    window_seconds: float = 20.0

@dataclass(frozen=True)
class HybridConfig:
    # Sliding Window
    window_seconds: float = 20.0
    minimum_window_seconds: float = 6.0
    grace_seconds: float = 5.0

    # Movement / Hesitation
    stop_speed_cm_s: float = 10.0
    movement_epsilon_cm: float = 1.0

    # XYZ-based Revisit
    revisit_radius_cm: float = 300.0
    departure_radius_cm: float = 900.0
    anchor_spacing_cm: float = 400.0
    revisit_min_elapsed_seconds: float = 8.0
    revisit_min_travel_cm: float = 1000.0
    revisit_full_count: int = 3
    max_anchors: int = 2000

    # Hybrid Formula
    weight_efficiency: float = 0.45
    weight_hesitation: float = 0.40
    weight_revisit: float = 0.15

    # Decision
    lost_threshold: float = 0.60

@dataclass(frozen=True)
class DynamicWeightedConfig:
    model_path: str = "models/lostness_dynamic_weights.json"


@dataclass(frozen=True)
class LearnedModelConfig:
    model_path: str = "models/lostness_random_forest.joblib"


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

    hybrid: HybridConfig = field(
        default_factory=HybridConfig
    )

    hybrid_accumulated: HybridConfig = field(
        default_factory=HybridConfig
    )

    hybrid_power: HybridConfig = field(
        default_factory=HybridConfig
    )

    learned_weighted: LearnedModelConfig = field(
        default_factory=lambda: LearnedModelConfig("models/lostness_weights.json")
    )
    learned_classifier: LearnedModelConfig = field(default_factory=LearnedModelConfig)
    logistic: LearnedModelConfig = field(
        default_factory=lambda: LearnedModelConfig("models/lostness_logistic.joblib")
    )
    learned_temporal: LearnedModelConfig = field(
        default_factory=lambda: LearnedModelConfig("models/lostness_temporal_forest.joblib")
    )

    dynamic_weighted: DynamicWeightedConfig = field(default_factory=DynamicWeightedConfig)

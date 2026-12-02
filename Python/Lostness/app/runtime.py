import threading

from .config import (
    AlgorithmType,
    LostnessConfig,
)

from .types import (
    IntentState,
    LostnessResult,
    TelemetryFrame,
)

from .algorithms.base import LostnessAlgorithm
from .algorithms.mock_weighted import MockWeightedAlgorithm
from .algorithms.hybrid import HybridAlgorithm
from .algorithms.goal_progress import GoalProgressAlgorithm
from .algorithms.dynamic_weighted import DynamicWeightedAlgorithm
from .algorithms.hybrid_accumulated import HybridAccumulatedAlgorithm
from .algorithms.hybrid_power import HybridPowerAlgorithm
from .algorithms.learned_weighted import LearnedWeightedAlgorithm
from .algorithms.learned_classifier import LearnedClassifierAlgorithm
from .algorithms.learned_temporal import LearnedTemporalAlgorithm


class _Session:
    def __init__(
        self,
        algorithm: LostnessAlgorithm,
    ):
        self.algorithm = algorithm
        self.lock = threading.RLock()


class LostnessRuntime:
    """
    Lostness 모듈의 외부 실행 인터페이스.

    역할:
    - Config 확인
    - 알고리즘 선택
    - 세션별 알고리즘 인스턴스 관리
    - update/reset/remove 전달
    """

    def __init__(
        self,
        config: LostnessConfig | None = None,
    ):
        self._config = (
            config
            if config is not None
            else LostnessConfig()
        )

        self._sessions: dict[str, _Session] = {}

        self._registry_lock = threading.RLock()

    def update(
        self,
        telemetry: TelemetryFrame,
        intent: IntentState,
    ) -> LostnessResult:

        if telemetry.session_id != intent.session_id:
            raise ValueError(
                "TelemetryFrame.session_id and "
                "IntentState.session_id do not match."
            )

        session = self._get_or_create_session(
            telemetry.session_id
        )

        with session.lock:
            return session.algorithm.update(
                telemetry,
                intent,
            )

    def reset(
        self,
        session_id: str,
    ) -> None:

        with self._registry_lock:
            session = self._sessions.get(
                session_id
            )

        if session is None:
            return

        with session.lock:
            session.algorithm.reset()

    def remove_session(
        self,
        session_id: str,
    ) -> None:

        with self._registry_lock:
            self._sessions.pop(
                session_id,
                None,
            )

    def clear(self) -> None:

        with self._registry_lock:
            self._sessions.clear()

    def _get_or_create_session(
        self,
        session_id: str,
    ) -> _Session:

        with self._registry_lock:
            session = self._sessions.get(
                session_id
            )

            if session is not None:
                return session

            session = _Session(
                self._create_algorithm()
            )

            self._sessions[session_id] = session

            return session

    def _create_algorithm(
        self,
    ) -> LostnessAlgorithm:

        if self._config.algorithm == AlgorithmType.GOAL_PROGRESS:
            return GoalProgressAlgorithm()

        if self._config.algorithm == AlgorithmType.DYNAMIC_WEIGHTED:
            return DynamicWeightedAlgorithm(self._config.dynamic_weighted)

        learned = {
            AlgorithmType.LEARNED_WEIGHTED: (LearnedWeightedAlgorithm, self._config.learned_weighted),
            AlgorithmType.LEARNED_CLASSIFIER: (LearnedClassifierAlgorithm, self._config.learned_classifier),
            AlgorithmType.LEARNED_TEMPORAL: (LearnedTemporalAlgorithm, self._config.learned_temporal),
        }
        if self._config.algorithm in learned:
            algorithm, config = learned[self._config.algorithm]
            return algorithm(config)

        if (
            self._config.algorithm
            == AlgorithmType.MOCK_WEIGHTED
        ):
            return MockWeightedAlgorithm(
                self._config.mock_weighted
            )

        if self._config.algorithm == AlgorithmType.HYBRID:
            return HybridAlgorithm(
                self._config.hybrid
            )

        if self._config.algorithm == AlgorithmType.HYBRID_ACCUMULATED:
            return HybridAccumulatedAlgorithm(
                self._config.hybrid_accumulated
            )

        if self._config.algorithm == AlgorithmType.HYBRID_POWER:
            return HybridPowerAlgorithm(
                self._config.hybrid_power
            )

        if (
            self._config.algorithm
            == AlgorithmType.RANDOM_FOREST
        ):
            raise NotImplementedError(
                "RandomForestAlgorithm is not implemented yet."
            )

        raise ValueError(
            f"Unsupported Lostness algorithm: "
            f"{self._config.algorithm}"
        )

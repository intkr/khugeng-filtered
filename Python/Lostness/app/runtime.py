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
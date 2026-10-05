from abc import ABC, abstractmethod

from ..types import (
    IntentState,
    LostnessResult,
    TelemetryFrame,
)


class LostnessAlgorithm(ABC):
    """
    모든 Lostness 알고리즘이 따라야 하는 최소 인터페이스.
    """

    @abstractmethod
    def update(
        self,
        telemetry: TelemetryFrame,
        intent: IntentState,
    ) -> LostnessResult:
        pass

    @abstractmethod
    def reset(self) -> None:
        pass
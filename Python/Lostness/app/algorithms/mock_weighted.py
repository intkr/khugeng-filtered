import math

from collections import deque
from dataclasses import dataclass

from .base import LostnessAlgorithm

from ..config import MockWeightedConfig

from ..types import (
    IntentMode,
    IntentState,
    LostnessResult,
    TelemetryFrame,
)


@dataclass(frozen=True)
class _Metrics:
    """
    MockWeightedAlgorithm 내부에서만 사용하는 계산 결과.
    외부 인터페이스가 아니다.
    """

    progress_failure: float
    revisit: float
    backtracking: float
    hesitation: float
    camera_scan: float


class MockWeightedAlgorithm(LostnessAlgorithm):
    """
    현재 MVP용 Lostness 알고리즘.

    RAW 입력
      -> 상태 누적
      -> 행동 분석
      -> 수치화
      -> 가중합
      -> LostnessResult

    전체 파이프라인을 이 클래스 하나가 책임진다.
    """

    def __init__(
        self,
        config: MockWeightedConfig,
    ):
        self.config = config

        self._window: deque[TelemetryFrame] = deque()

        self._accepted_intent: IntentState | None = None

        self._current_goal_id: str | None = None
        self._current_goal_epoch: int = 0

        self._grace_until: float = 0.0

        self._last_telemetry_sequence: int = -1
        self._last_intent_based_on_sequence: int = -1

        self._last_result: LostnessResult | None = None

    # ========================================================
    # Public
    # ========================================================

    def update(
        self,
        telemetry: TelemetryFrame,
        intent: IntentState,
    ) -> LostnessResult:

        # 1. 과거 / 중복 Telemetry는 무시한다.
        if telemetry.sequence <= self._last_telemetry_sequence:
            return self._previous_or_disabled()

        self._last_telemetry_sequence = telemetry.sequence

        # 2. 최신 Intent를 선택한다.
        active_intent = self._accept_intent(intent)

        # 3. EXPLORING이면 Lostness를 비활성화한다.
        if active_intent.mode == IntentMode.EXPLORING:
            self._enter_exploring(
                active_intent.goal_epoch
            )

            return self._save_result(
                LostnessResult(
                    enabled=False,
                    goal_id=None,
                    goal_epoch=active_intent.goal_epoch,
                    lost_score=0.0,
                    is_lost=False,
                    in_grace_period=False,
                )
            )

        assert active_intent.goal_id is not None

        # 4. Goal 또는 GoalEpoch가 변경되었는지 확인한다.
        if self._goal_changed(active_intent):
            self._enter_goal(
                goal_id=active_intent.goal_id,
                goal_epoch=active_intent.goal_epoch,
                timestamp=telemetry.timestamp,
            )

        # 5. 현재 Goal에 대한 거리 정보가 없으면 판정하지 않는다.
        if self._goal_distance(telemetry) is None:
            return self._save_result(
                self._disabled_result(
                    telemetry.timestamp
                )
            )

        # 6. RAW Telemetry를 Window에 추가한다.
        self._window.append(telemetry)

        self._trim_window(
            telemetry.timestamp
        )

        # 7. Grace Period
        if self._is_in_grace(
            telemetry.timestamp
        ):
            return self._save_result(
                LostnessResult(
                    enabled=False,
                    goal_id=self._current_goal_id,
                    goal_epoch=self._current_goal_epoch,
                    lost_score=0.0,
                    is_lost=False,
                    in_grace_period=True,
                )
            )

        # 8. 최소 분석 구간이 아직 부족하다.
        if not self._window_ready():
            return self._save_result(
                self._disabled_result(
                    telemetry.timestamp
                )
            )

        # 9. RAW -> 분석 / 수치화
        metrics = self._analyze()

        # 10. 가중 공식 적용
        lost_score = self._calculate_score(
            metrics
        )

        # 11. Threshold 판정
        is_lost = (
            lost_score
            >= self.config.lost_threshold
        )

        return self._save_result(
            LostnessResult(
                enabled=True,
                goal_id=self._current_goal_id,
                goal_epoch=self._current_goal_epoch,
                lost_score=lost_score,
                is_lost=is_lost,
                in_grace_period=False,
            )
        )

    def reset(self) -> None:

        self._window.clear()

        self._accepted_intent = None

        self._current_goal_id = None
        self._current_goal_epoch = 0

        self._grace_until = 0.0

        self._last_telemetry_sequence = -1
        self._last_intent_based_on_sequence = -1

        self._last_result = None

    # ========================================================
    # Intent
    # ========================================================

    def _accept_intent(
        self,
        intent: IntentState,
    ) -> IntentState:

        if self._accepted_intent is None:
            self._accepted_intent = intent
            self._last_intent_based_on_sequence = (
                intent.based_on_sequence
            )
            return intent

        # 이전 Telemetry를 기준으로 나온 늦은 Intent는 폐기한다.
        if (
            intent.based_on_sequence
            < self._last_intent_based_on_sequence
        ):
            return self._accepted_intent

        # 같은 입력 기준인데 GoalEpoch가 뒤로 가는 것도 폐기한다.
        if (
            intent.based_on_sequence
            == self._last_intent_based_on_sequence
            and
            intent.goal_epoch
            < self._accepted_intent.goal_epoch
        ):
            return self._accepted_intent

        self._accepted_intent = intent
        self._last_intent_based_on_sequence = (
            intent.based_on_sequence
        )

        return intent

    # ========================================================
    # Goal
    # ========================================================

    def _goal_changed(
        self,
        intent: IntentState,
    ) -> bool:

        return (
            intent.goal_id != self._current_goal_id
            or
            intent.goal_epoch != self._current_goal_epoch
        )

    def _enter_goal(
        self,
        goal_id: str,
        goal_epoch: int,
        timestamp: float,
    ) -> None:

        self._current_goal_id = goal_id
        self._current_goal_epoch = goal_epoch

        self._window.clear()

        self._grace_until = (
            timestamp
            + self.config.grace_seconds
        )

    def _enter_exploring(
        self,
        goal_epoch: int,
    ) -> None:

        self._current_goal_id = None
        self._current_goal_epoch = goal_epoch

        self._window.clear()
        self._grace_until = 0.0

    # ========================================================
    # Sliding Window
    # ========================================================

    def _trim_window(
        self,
        current_time: float,
    ) -> None:

        oldest_allowed = (
            current_time
            - self.config.window_seconds
        )

        while (
            self._window
            and
            self._window[0].timestamp
            < oldest_allowed
        ):
            self._window.popleft()

    def _window_ready(self) -> bool:

        if len(self._window) < 2:
            return False

        duration = (
            self._window[-1].timestamp
            - self._window[0].timestamp
        )

        return (
            duration
            >= self.config.minimum_window_seconds
        )

    # ========================================================
    # Analysis
    # ========================================================

    def _analyze(self) -> _Metrics:

        return _Metrics(
            progress_failure=(
                self._calculate_progress_failure()
            ),
            revisit=(
                self._calculate_revisit()
            ),
            backtracking=(
                self._calculate_backtracking()
            ),
            hesitation=(
                self._calculate_hesitation()
            ),
            camera_scan=(
                self._calculate_camera_scan()
            ),
        )

    def _calculate_progress_failure(
        self,
    ) -> float:

        first_distance = self._goal_distance(
            self._window[0]
        )

        last_distance = self._goal_distance(
            self._window[-1]
        )

        if (
            first_distance is None
            or last_distance is None
        ):
            return 0.0

        duration = (
            self._window[-1].timestamp
            - self._window[0].timestamp
        )

        if duration <= 0:
            return 0.0

        progress_cm = (
            first_distance
            - last_distance
        )

        progress_rate = (
            progress_cm / duration
        )

        progress_success = self._clamp01(
            progress_rate
            / self.config.good_progress_cm_s
        )

        return 1.0 - progress_success

    def _calculate_revisit(
        self,
    ) -> float:

        region_sequence: list[str] = []

        for frame in self._window:

            if frame.region_id is None:
                continue

            if (
                not region_sequence
                or
                region_sequence[-1]
                != frame.region_id
            ):
                region_sequence.append(
                    frame.region_id
                )

        visited: set[str] = set()
        revisit_count = 0

        for region in region_sequence:

            if region in visited:
                revisit_count += 1

            visited.add(region)

        return self._clamp01(
            revisit_count
            / self.config.revisit_full_count
        )

    def _calculate_backtracking(
        self,
    ) -> float:

        frames = list(self._window)

        valid_steps = 0
        backtracking_steps = 0

        for previous, current in zip(
            frames,
            frames[1:],
        ):
            previous_distance = self._goal_distance(
                previous
            )

            current_distance = self._goal_distance(
                current
            )

            if (
                previous_distance is None
                or current_distance is None
            ):
                continue

            if (
                self._speed(current)
                < self.config.stop_speed_cm_s
            ):
                continue

            valid_steps += 1

            distance_delta = (
                current_distance
                - previous_distance
            )

            if (
                distance_delta
                > self.config.progress_step_epsilon_cm
            ):
                backtracking_steps += 1

        if valid_steps == 0:
            return 0.0

        return (
            backtracking_steps
            / valid_steps
        )

    def _calculate_hesitation(
        self,
    ) -> float:

        if not self._window:
            return 0.0

        stopped_count = sum(
            1
            for frame in self._window
            if (
                self._speed(frame)
                < self.config.stop_speed_cm_s
            )
        )

        return (
            stopped_count
            / len(self._window)
        )

    def _calculate_camera_scan(
        self,
    ) -> float:

        frames = list(self._window)

        total_rotation = 0.0

        for previous, current in zip(
            frames,
            frames[1:],
        ):
            total_rotation += (
                self._shortest_angle_delta(
                    previous.camera_yaw,
                    current.camera_yaw,
                )
            )

        return self._clamp01(
            total_rotation
            / self.config.camera_scan_full_deg
        )

    # ========================================================
    # Formula
    # ========================================================

    def _calculate_score(
        self,
        metrics: _Metrics,
    ) -> float:

        score = (
            self.config.weight_progress_failure
            * metrics.progress_failure

            + self.config.weight_revisit
            * metrics.revisit

            + self.config.weight_backtracking
            * metrics.backtracking

            + self.config.weight_hesitation
            * metrics.hesitation

            + self.config.weight_camera_scan
            * metrics.camera_scan
        )

        return self._clamp01(score)

    # ========================================================
    # Utility
    # ========================================================

    def _goal_distance(
        self,
        telemetry: TelemetryFrame,
    ) -> float | None:

        if self._current_goal_id is None:
            return None

        return telemetry.poi_nav_distance_cm.get(
            self._current_goal_id
        )

    @staticmethod
    def _speed(
        telemetry: TelemetryFrame,
    ) -> float:

        velocity = telemetry.velocity_cm_s

        return math.sqrt(
            velocity.x ** 2
            + velocity.y ** 2
            + velocity.z ** 2
        )

    @staticmethod
    def _shortest_angle_delta(
        previous: float,
        current: float,
    ) -> float:

        delta = (
            current
            - previous
            + 180.0
        ) % 360.0 - 180.0

        return abs(delta)

    @staticmethod
    def _clamp01(
        value: float,
    ) -> float:

        return max(
            0.0,
            min(1.0, value),
        )

    def _is_in_grace(
        self,
        timestamp: float,
    ) -> bool:

        return timestamp < self._grace_until

    def _disabled_result(
        self,
        timestamp: float,
    ) -> LostnessResult:

        return LostnessResult(
            enabled=False,
            goal_id=self._current_goal_id,
            goal_epoch=self._current_goal_epoch,
            lost_score=0.0,
            is_lost=False,
            in_grace_period=(
                self._is_in_grace(timestamp)
            ),
        )

    def _save_result(
        self,
        result: LostnessResult,
    ) -> LostnessResult:

        self._last_result = result

        return result

    def _previous_or_disabled(
        self,
    ) -> LostnessResult:

        if self._last_result is not None:
            return self._last_result

        return LostnessResult(
            enabled=False,
            goal_id=self._current_goal_id,
            goal_epoch=self._current_goal_epoch,
            lost_score=0.0,
            is_lost=False,
            in_grace_period=False,
        )
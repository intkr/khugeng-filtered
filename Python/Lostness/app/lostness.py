from collections import deque

from app.config import SETTINGS
from app.features import extract_features
from app.schemas import (
    IntentMode,
    IntentState,
    LostnessResult,
    TelemetryFrame,
)


class LostnessEngine:
    def __init__(self):
        self._frames: deque[TelemetryFrame] = deque()

        self._goal_id: str | None = None
        self._goal_epoch: int = 0

        self._grace_until: float = 0.0

    def clear(self):
        self._frames.clear()

        self._goal_id = None
        self._goal_epoch = 0

        self._grace_until = 0.0

    def _activate_goal(
        self,
        intent: IntentState,
        timestamp: float,
    ):
        self._frames.clear()

        self._goal_id = intent.goal_id
        self._goal_epoch = intent.goal_epoch

        self._grace_until = (
            timestamp
            + SETTINGS.GRACE_SECONDS
        )

    def on_intent_state(
        self,
        intent: IntentState,
        timestamp: float,
    ):
        """
        B의 상태가 비동기로 들어왔을 때 호출.
        """

        if intent.mode == IntentMode.EXPLORING:
            self._frames.clear()

            self._goal_id = None
            self._goal_epoch = intent.goal_epoch

            self._grace_until = 0.0
            return

        changed = (
            self._goal_id != intent.goal_id
            or self._goal_epoch != intent.goal_epoch
        )

        if changed:
            self._activate_goal(
                intent,
                timestamp,
            )

    def _trim_window(
        self,
        current_timestamp: float,
    ):
        cutoff = (
            current_timestamp
            - SETTINGS.WINDOW_SECONDS
        )

        while (
            self._frames
            and self._frames[0].timestamp < cutoff
        ):
            self._frames.popleft()

    def _disabled_result(
        self,
        intent: IntentState,
        reason: str,
    ) -> LostnessResult:
        return LostnessResult(
            enabled=False,

            goal_id=intent.goal_id,
            goal_epoch=intent.goal_epoch,

            lost_score=0.0,
            is_lost=False,

            in_grace_period=False,

            reason=reason,

            features=None,
        )

    def update(
        self,
        frame: TelemetryFrame,
        intent: IntentState,
    ) -> LostnessResult:

        # --------------------------------
        # Intent와 동기화
        # --------------------------------

        self.on_intent_state(
            intent,
            frame.timestamp,
        )

        # --------------------------------
        # Exploring이면 C OFF
        # --------------------------------

        if intent.mode == IntentMode.EXPLORING:
            return self._disabled_result(
                intent,
                "intent_exploring",
            )

        assert intent.goal_id is not None

        goal_id = intent.goal_id

        # --------------------------------
        # 필요한 POI distance 존재 여부
        # --------------------------------

        if goal_id not in frame.poi_nav_distance_cm:
            return self._disabled_result(
                intent,
                f"missing_nav_distance:{goal_id}",
            )

        # --------------------------------
        # Window 추가
        # --------------------------------

        self._frames.append(frame)

        self._trim_window(frame.timestamp)

        # 현재 Window 안에서 해당 goal distance가
        # 없는 frame 제거
        self._frames = deque(
            f
            for f in self._frames
            if goal_id in f.poi_nav_distance_cm
        )

        # --------------------------------
        # Grace Period
        # --------------------------------

        if frame.timestamp < self._grace_until:
            features = None

            if len(self._frames) >= 2:
                features = extract_features(
                    list(self._frames),
                    goal_id,
                )

            return LostnessResult(
                enabled=True,

                goal_id=goal_id,
                goal_epoch=intent.goal_epoch,

                lost_score=0.0,
                is_lost=False,

                in_grace_period=True,

                reason="goal_change_grace_period",

                features=features,
            )

        # --------------------------------
        # Warm-up
        # --------------------------------

        if len(self._frames) < 2:
            return LostnessResult(
                enabled=True,

                goal_id=goal_id,
                goal_epoch=intent.goal_epoch,

                lost_score=0.0,
                is_lost=False,

                in_grace_period=False,

                reason="warming_up",

                features=None,
            )

        window_seconds = (
            self._frames[-1].timestamp
            - self._frames[0].timestamp
        )

        features = extract_features(
            list(self._frames),
            goal_id,
        )

        if (
            window_seconds
            < SETTINGS.MIN_WINDOW_SECONDS
        ):
            return LostnessResult(
                enabled=True,

                goal_id=goal_id,
                goal_epoch=intent.goal_epoch,

                lost_score=0.0,
                is_lost=False,

                in_grace_period=False,

                reason="warming_up",

                features=features,
            )

        # --------------------------------
        # MVP Lostness 공식
        # --------------------------------

        lost_score = (
            SETTINGS.W_PROGRESS_FAILURE
            * features.progress_failure

            + SETTINGS.W_REVISIT
            * features.revisit_score

            + SETTINGS.W_BACKTRACKING
            * features.backtracking_score

            + SETTINGS.W_HESITATION
            * features.hesitation_ratio

            + SETTINGS.W_CAMERA_SCAN
            * features.camera_scan_score
        )

        lost_score = max(
            0.0,
            min(1.0, lost_score),
        )

        is_lost = (
            lost_score
            >= SETTINGS.LOST_THRESHOLD
        )

        return LostnessResult(
            enabled=True,

            goal_id=goal_id,
            goal_epoch=intent.goal_epoch,

            lost_score=lost_score,
            is_lost=is_lost,

            in_grace_period=False,

            reason=(
                "lost"
                if is_lost
                else "normal_navigation"
            ),

            features=features,
        )
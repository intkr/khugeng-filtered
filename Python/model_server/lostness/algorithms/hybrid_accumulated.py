"""Continuous-space hybrid Lostness algorithm (efficiency + hesitation + revisit).

Input/output contract is identical to the existing MockWeightedAlgorithm.
The caller supplies an algorithm-specific settings object (normally HybridConfig
from app.config). No configuration defaults are defined in this file.
"""

import math
from collections import deque
from dataclasses import dataclass

from .base import LostnessAlgorithm
from ..types import IntentMode, IntentState, LostnessResult, TelemetryFrame, Vec3


@dataclass(frozen=True)
class _Metrics:
    efficiency: float
    hesitation: float
    revisit: float


@dataclass
class _Anchor:
    position: Vec3
    last_visit_time: float
    last_visit_travel_cm: float
    departed: bool = False


class HybridAccumulatedAlgorithm(LostnessAlgorithm):
    """Complete RAW-to-result pipeline for one play session.

    E = 1 - clamp01((start_goal_distance - end_goal_distance) / traveled_cm)
        E=0 by convention when path length is unobservable (~0 cm).
    H = stopped_seconds / observed_seconds
    R = clamp01(revisit_event_count_in_window / revisit_full_count)
    L = sqrt(wE*E**2 + wH*H**2 + wR*R**2)
    final L = clamp01(L + accumulated_bonus) (experimental bounded time bonus)

    Goal changes (goal_id / goal_epoch) reset windows, revisit history and grace.
    No Region ID or graph nodes are required. NavMesh distance can replace the
    goal-distance source later without modifying the public interfaces.
    """

    # Experimental post-processing: keep the original E/H/R and RMS unchanged.
    ACCUMULATION_START_SCORE = 0.30
    ACCUMULATION_MIN_E = 0.20
    ACCUMULATION_GAIN_PER_SECOND = 0.20
    ACCUMULATION_DECAY_PER_SECOND = 0.04
    ACCUMULATION_MAX_BONUS = 0.30
    ACCUMULATION_MAX_DT_SECONDS = 2.0

    def __init__(self, config):
        self.config = config
        self.reset()

    def reset(self) -> None:
        self._window: deque[TelemetryFrame] = deque()
        self._revisit_events: deque[float] = deque()
        self._anchors: deque[_Anchor] = deque()
        self._last_position: Vec3 | None = None
        self._total_traveled_cm = 0.0

        self._accepted_intent: IntentState | None = None
        self._current_goal_id: str | None = None
        self._current_goal_epoch = 0
        self._grace_until = 0.0
        self._last_sequence = -1
        self._last_timestamp = float("-inf")
        self._last_intent_based_on_sequence = -1
        self._last_result: LostnessResult | None = None
        self._accumulated_score = 0.0
        self._last_scored_timestamp: float | None = None

    def update(self, telemetry: TelemetryFrame, intent: IntentState) -> LostnessResult:
        # A direct caller may accidentally replay old frames; do not mutate state.
        if telemetry.sequence <= self._last_sequence or telemetry.timestamp <= self._last_timestamp:
            return self._last_result or self._disabled_result()

        self._last_sequence = telemetry.sequence
        self._last_timestamp = telemetry.timestamp
        active_intent = self._accept_intent(intent)

        if active_intent.mode == IntentMode.EXPLORING:
            self._clear_goal_state()
            self._current_goal_epoch = active_intent.goal_epoch
            return self._save_result(self._disabled_result())

        if active_intent.goal_id is None:
            raise ValueError("COMMITTED IntentState requires goal_id")

        if (active_intent.goal_id != self._current_goal_id
                or active_intent.goal_epoch != self._current_goal_epoch):
            self._clear_goal_state()
            self._current_goal_id = active_intent.goal_id
            self._current_goal_epoch = active_intent.goal_epoch
            self._grace_until = telemetry.timestamp + self.config.grace_seconds

        # Prevent -1 (missing objective distance) from poisoning the feature window.
        if self._valid_goal_distance(telemetry) is None:
            self._window.clear()
            self._revisit_events.clear()
            self._anchors.clear()
            self._last_position = None
            self._total_traveled_cm = 0.0
            self._accumulated_score = 0.0
            self._last_scored_timestamp = None

            return self._save_result(self._disabled_result(
                in_grace=telemetry.timestamp < self._grace_until
            ))

        self._accumulate_position(telemetry)
        self._window.append(telemetry)
        self._trim_window(telemetry.timestamp)

        if telemetry.timestamp < self._grace_until:
            return self._save_result(self._disabled_result(in_grace=True))

        if not self._window_ready():
            return self._save_result(self._disabled_result())

        metrics = self._analyze()
        score = math.sqrt(
            self.config.weight_efficiency * metrics.efficiency ** 2
            + self.config.weight_hesitation * metrics.hesitation ** 2
            + self.config.weight_revisit * metrics.revisit ** 2
        )
        score = self._clamp01(score)
        raw_score = score

        # The first valid scoring tick initializes time without adding a bonus.
        if self._last_scored_timestamp is None:
            dt = 0.0
        else:
            dt = min(
                max(0.0, telemetry.timestamp - self._last_scored_timestamp),
                self.ACCUMULATION_MAX_DT_SECONDS,
            )
        self._last_scored_timestamp = telemetry.timestamp

        # An H-only stationary period must not keep increasing the time bonus.
        can_accumulate = (
            raw_score >= self.ACCUMULATION_START_SCORE
            and (metrics.efficiency >= self.ACCUMULATION_MIN_E or metrics.revisit > 0.0)
        )
        if can_accumulate:
            self._accumulated_score = min(
                self.ACCUMULATION_MAX_BONUS,
                self._accumulated_score + self.ACCUMULATION_GAIN_PER_SECOND * dt
                * (raw_score - self.ACCUMULATION_START_SCORE),
            )
        else:
            self._accumulated_score = max(
                0.0,
                self._accumulated_score - self.ACCUMULATION_DECAY_PER_SECOND * dt,
            )

        score = self._clamp01(raw_score + self._accumulated_score)
        return self._save_result(LostnessResult(
            enabled=True,
            goal_id=self._current_goal_id,
            goal_epoch=self._current_goal_epoch,
            lost_score=score,
            is_lost=score >= self.config.lost_threshold,
            in_grace_period=False,
        ))

    def _accept_intent(self, intent: IntentState) -> IntentState:
        if self._accepted_intent is None:
            self._accepted_intent = intent
            self._last_intent_based_on_sequence = intent.based_on_sequence
            return intent
        if intent.based_on_sequence < self._last_intent_based_on_sequence:
            return self._accepted_intent
        if (intent.based_on_sequence == self._last_intent_based_on_sequence
                and intent.goal_epoch < self._accepted_intent.goal_epoch):
            return self._accepted_intent
        self._accepted_intent = intent
        self._last_intent_based_on_sequence = intent.based_on_sequence
        return intent

    def _clear_goal_state(self) -> None:
        self._window.clear()
        self._revisit_events.clear()
        self._anchors.clear()
        self._last_position = None
        self._total_traveled_cm = 0.0
        self._current_goal_id = None
        self._grace_until = 0.0
        self._accumulated_score = 0.0
        self._last_scored_timestamp = None

    def _accumulate_position(self, frame: TelemetryFrame) -> None:
        now = frame.timestamp
        position = frame.position
        if self._last_position is not None:
            self._total_traveled_cm += self._distance(position, self._last_position)
        self._last_position = position

        # Count at most ONE revisit event per frame, even if multiple anchors match.
        revisit_detected = False
        closest_anchor_distance = float("inf")
        for anchor in self._anchors:
            d = self._distance(position, anchor.position)
            closest_anchor_distance = min(closest_anchor_distance, d)

            if d >= self.config.departure_radius_cm:
                anchor.departed = True
            elif d <= self.config.revisit_radius_cm and anchor.departed:
                time_away = now - anchor.last_visit_time
                travel_away = self._total_traveled_cm - anchor.last_visit_travel_cm
                if (time_away >= self.config.revisit_min_elapsed_seconds
                        and travel_away >= self.config.revisit_min_travel_cm):
                    revisit_detected = True
                # A return is a single entry event, not repeated every subsequent tick.
                anchor.departed = False
                anchor.last_visit_time = now
                anchor.last_visit_travel_cm = self._total_traveled_cm

        if revisit_detected:
            self._revisit_events.append(now)

        if closest_anchor_distance >= self.config.anchor_spacing_cm:
            self._anchors.append(_Anchor(
                position=position,
                last_visit_time=now,
                last_visit_travel_cm=self._total_traveled_cm,
            ))
            if len(self._anchors) > self.config.max_anchors:
                self._anchors.popleft()

    def _trim_window(self, now: float) -> None:
        cutoff = now - self.config.window_seconds
        while self._window and self._window[0].timestamp < cutoff:
            self._window.popleft()
        while self._revisit_events and self._revisit_events[0] < cutoff:
            self._revisit_events.popleft()

    def _window_ready(self) -> bool:
        return (len(self._window) >= 2
                and self._window[-1].timestamp - self._window[0].timestamp
                >= self.config.minimum_window_seconds)

    def _analyze(self) -> _Metrics:
        return _Metrics(
            efficiency=self._calculate_inefficiency(),
            hesitation=self._calculate_hesitation(),
            revisit=self._calculate_revisit(),
        )

    def _calculate_inefficiency(self) -> float:
        frames = list(self._window)
        total_travel = sum(self._distance(a.position, b.position)
                           for a, b in zip(frames, frames[1:]))
        if total_travel <= self.config.movement_epsilon_cm:
            # No meaningful movement: efficiency is UNOBSERVABLE, not maximally bad.
            # H handles the stationary case. This convention is experimental.
            return 0.0
        start_d = self._valid_goal_distance(frames[0])
        end_d = self._valid_goal_distance(frames[-1])
        if start_d is None or end_d is None:
            return 0.0
        net_progress = start_d - end_d
        return 1.0 - self._clamp01(net_progress / total_travel)

    def _calculate_hesitation(self) -> float:
        frames = list(self._window)
        duration = frames[-1].timestamp - frames[0].timestamp
        if duration <= 0:
            return 0.0
        stopped_seconds = sum(
            (cur.timestamp - prev.timestamp)
            for prev, cur in zip(frames, frames[1:])
            if self._speed(cur.velocity_cm_s) < self.config.stop_speed_cm_s
        )
        return self._clamp01(stopped_seconds / duration)

    def _calculate_revisit(self) -> float:
        return self._clamp01(len(self._revisit_events) / self.config.revisit_full_count)

    def _valid_goal_distance(self, frame: TelemetryFrame) -> float | None:
        if self._current_goal_id is None:
            return None
        distance = frame.poi_nav_distance_cm.get(self._current_goal_id)
        if distance is None or not math.isfinite(distance) or distance < 0:
            return None
        return distance

    def _disabled_result(self, in_grace: bool = False) -> LostnessResult:
        return LostnessResult(
            enabled=False,
            goal_id=self._current_goal_id,
            goal_epoch=self._current_goal_epoch,
            lost_score=0.0,
            is_lost=False,
            in_grace_period=in_grace,
        )

    def _save_result(self, result: LostnessResult) -> LostnessResult:
        self._last_result = result
        return result

    @staticmethod
    def _clamp01(value: float) -> float:
        return max(0.0, min(1.0, value))

    @staticmethod
    def _distance(a: Vec3, b: Vec3) -> float:
        return math.sqrt((a.x - b.x)**2 + (a.y - b.y)**2 + (a.z - b.z)**2)

    @staticmethod
    def _speed(v: Vec3) -> float:
        return math.sqrt(v.x**2 + v.y**2 + v.z**2)

    def get_diagnostics(self) -> dict:
        """Read-only snapshot for offline analysis; never alters algorithm state.

        E/H/R are computed even during warm-up or grace if two samples exist.
        They are *preview features*, not a committed LostnessResult while disabled.
        Weighted terms are w*feature**2, matching the square-root formula.
        Returns None for features that cannot yet be measured.
        """
        frames = list(self._window)
        duration = (
            frames[-1].timestamp - frames[0].timestamp
            if len(frames) >= 2 else 0.0
        )
        snapshot = {
            "window_samples": len(frames),
            "window_seconds": duration,
            "revisit_events": len(self._revisit_events),
            "E": None,
            "H": None,
            "R": None,
            "weight_E": self.config.weight_efficiency,
            "weight_H": self.config.weight_hesitation,
            "weight_R": self.config.weight_revisit,
            "weighted_E": None,
            "weighted_H": None,
            "weighted_R": None,
            "term_E": None,
            "term_H": None,
            "term_R": None,
            "sum_of_terms": None,
            "score_preview": None,
            "traveled_window_cm": None,
            "net_progress_cm": None,
            "raw_score": None,
            "accumulated_bonus": self._accumulated_score,
            "final_score": None,
        }
        if len(frames) < 2 or duration <= 0:
            return snapshot

        metrics = self._analyze()
        wE = self.config.weight_efficiency
        wH = self.config.weight_hesitation
        wR = self.config.weight_revisit
        tE = wE * metrics.efficiency ** 2
        tH = wH * metrics.hesitation ** 2
        tR = wR * metrics.revisit ** 2
        total = tE + tH + tR
        traveled = sum(
            self._distance(a.position, b.position)
            for a, b in zip(frames, frames[1:])
        )
        start_d = self._valid_goal_distance(frames[0])
        end_d = self._valid_goal_distance(frames[-1])
        progress = (
            start_d - end_d
            if start_d is not None and end_d is not None else None
        )
        snapshot.update({
            "E": metrics.efficiency,
            "H": metrics.hesitation,
            "R": metrics.revisit,
            "weighted_E": wE * metrics.efficiency,
            "weighted_H": wH * metrics.hesitation,
            "weighted_R": wR * metrics.revisit,
            "term_E": tE,
            "term_H": tH,
            "term_R": tR,
            "sum_of_terms": total,
            "score_preview": self._clamp01(math.sqrt(total)),
            "traveled_window_cm": traveled,
            "net_progress_cm": progress,
            "raw_score": self._clamp01(math.sqrt(total)),
            "accumulated_bonus": self._accumulated_score,
            "final_score": (
                self._last_result.lost_score
                if self._last_result is not None and self._last_result.enabled
                else None
            ),
        })
        return snapshot

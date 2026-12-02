"""Causal navigation evidence for a single committed goal."""

import json
import math
from collections import deque
from dataclasses import dataclass
from pathlib import Path

from ..types import IntentMode, IntentState, LostnessResult, TelemetryFrame, Vec3
from .base import LostnessAlgorithm


WINDOWS = (8, 24)
FEATURE_NAMES = ("retreat_from_best", "remaining_route_fraction", "remaining_route_log_m") + tuple(
    f"{metric}_{seconds}s"
    for seconds in WINDOWS
    for metric in ("route_progress", "winding", "camera_turn_rate", "stopped_fraction")
)
MODEL_PATH = Path(__file__).with_name("goal_progress_model.json")


@dataclass(frozen=True)
class _Sample:
    time: float
    position: Vec3
    distance: float
    yaw: float
    travel: float
    turns: float
    stopped: float


def _distance(a, b):
    return math.hypot(a.x - b.x, a.y - b.y, a.z - b.z)


class GoalHistory:
    """Reset at every interruption, including an unavailable NavMesh route."""

    def __init__(self):
        self.windows = [deque() for _ in WINDOWS]
        self.best = math.inf
        self.farthest = 0.0

    def clear(self):
        for window in self.windows:
            window.clear()
        self.best = math.inf
        self.farthest = 0.0

    def observe(self, frame, distance):
        now = frame.timestamp
        p, v = frame.position, frame.velocity_cm_s
        if (distance is None or distance < 0 or not all(math.isfinite(x) for x in
                (distance, p.x, p.y, p.z, v.x, v.y, v.z, frame.camera_yaw))):
            self.clear()
            return None

        if self.windows[0] and now - self.windows[0][-1].time > 3:
            self.clear()
        travel = turns = stopped = 0.0
        if self.windows[0]:
            prev = self.windows[0][-1]
            travel = prev.travel + _distance(prev.position, p)
            turns = prev.turns + abs((frame.camera_yaw - prev.yaw + 180) % 360 - 180)
            stopped = prev.stopped
            if math.hypot(v.x, v.y, v.z) < 10:
                stopped += now - prev.time
        self.best = min(self.best, distance)
        self.farthest = max(self.farthest, distance)
        sample = _Sample(now, p, distance, frame.camera_yaw, travel, turns, stopped)
        # log distance in metres: distinguish a short detour from sustained retreat.
        values = [math.log1p((distance - self.best) / 100), distance / max(self.farthest, 1),
                  math.log1p(distance / 100)]
        for seconds, window in zip(WINDOWS, self.windows):
            window.append(sample)
            while len(window) > 1 and window[1].time <= now - seconds:
                window.popleft()
            start = window[0]
            dt = now - start.time
            if dt <= 0:
                continue
            path = travel - start.travel
            # The 1 Hz NavMesh cache can jump even on a smooth 10 Hz trajectory.
            efficiency = (start.distance - distance) / max(path, 100)
            winding = (path - _distance(start.position, p)) / max(path, 100)
            values.extend((max(-1, min(1, efficiency)), max(0, min(1, winding)),
                           math.log1p((turns - start.turns) / dt / 10),
                           (stopped - start.stopped) / dt))
        if now - self.windows[-1][0].time < 6:
            return None
        return tuple(values)


@dataclass(frozen=True)
class ProgressModel:
    intercept: float
    weights: tuple[float, ...]

    @classmethod
    def load(cls, path=MODEL_PATH):
        data = json.loads(path.read_text(encoding="utf-8"))
        if data["version"] != 1 or data["features"] != list(FEATURE_NAMES):
            raise ValueError("Incompatible goal progress model")
        model = cls(data["intercept"], tuple(data["weights"]))
        if len(model.weights) != len(FEATURE_NAMES) or not all(
                math.isfinite(x) for x in (*model.weights, model.intercept)):
            raise ValueError("Invalid goal progress coefficients")
        return model

    def score(self, features):
        logit = self.intercept + sum(w * x for w, x in zip(self.weights, features))
        learned = 1 / (1 + math.exp(-max(-60, min(60, logit))))
        # Keep clear directional behaviour meaningful even on route lengths
        # poorly represented by the few labelled quests.
        approach = features[FEATURE_NAMES.index("route_progress_8s")]
        turns_per_second = 10 * math.expm1(features[FEATURE_NAMES.index("camera_turn_rate_8s")])
        retreat_metres = math.expm1(features[FEATURE_NAMES.index("retreat_from_best")])
        # Full retreat evidence: moving 10 m away while scanning 90 degrees/s.
        searching = min(max(0, -approach), turns_per_second / 90, retreat_metres / 10)
        # A direct approach with a steady view suppresses spurious alerts on long routes.
        direct = max(0, approach) * max(0, 1 - turns_per_second / 45)
        return max(searching, min(learned, 1 - direct))


class GoalProgressAlgorithm(LostnessAlgorithm):
    def __init__(self, model=None):
        self.model = model if model is not None else ProgressModel.load()
        self.reset()

    def reset(self):
        self.history = GoalHistory()
        self.intent = None
        self.sequence = -1
        self.timestamp = -math.inf
        self.grace_until = -math.inf
        self.features = None
        self.result = LostnessResult(False, None, 0, 0.0, False, False)

    def update(self, telemetry: TelemetryFrame, intent: IntentState) -> LostnessResult:
        now = telemetry.timestamp
        if (not math.isfinite(now) or telemetry.sequence <= self.sequence
                or now <= self.timestamp):
            return self.result
        self.sequence, self.timestamp = telemetry.sequence, now
        if self.intent is None or ((intent.based_on_sequence, intent.goal_epoch) >=
                                   (self.intent.based_on_sequence, self.intent.goal_epoch)):
            self.intent = intent
        active = self.intent
        if (active.goal_id, active.goal_epoch) != (self.result.goal_id, self.result.goal_epoch):
            self.history.clear()
            self.grace_until = now + 5
        self.features = None
        committed = active.mode == IntentMode.COMMITTED
        if committed:
            self.features = self.history.observe(
                telemetry, telemetry.poi_nav_distance_cm.get(active.goal_id))
        enabled = self.features is not None
        score = self.model.score(self.features) if enabled else 0.0
        self.result = LostnessResult(enabled, active.goal_id, active.goal_epoch,
                                     score, enabled and score >= 0.5,
                                     committed and now < self.grace_until)
        return self.result

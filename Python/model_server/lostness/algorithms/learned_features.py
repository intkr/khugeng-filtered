"""Shared causal feature path for offline preparation and online algorithms."""

import math
from collections import deque

FEATURE_NAMES = (
    "E", "H", "R", "traveled_window_cm", "net_progress_cm",
    "speed_cm_s", "camera_pitch_deg",
)


def feature_values(algorithm, telemetry):
    snapshot = algorithm.get_diagnostics()
    values = [snapshot[name] for name in FEATURE_NAMES[:5]]
    values.extend((
        math.hypot(telemetry.velocity_cm_s.x, telemetry.velocity_cm_s.y),
        telemetry.camera_pitch,
    ))
    if any(value is None or not math.isfinite(value) for value in values):
        raise ValueError("Enabled Lostness window contains invalid features")
    return values


class FeatureHistory:
    def __init__(self, steps, sample_seconds):
        self.steps = steps
        self.sample_seconds = sample_seconds
        self.reset()

    def reset(self):
        self.values = deque(maxlen=self.steps)
        self.goal = None
        self.timestamp = None

    def add(self, telemetry, result, values):
        goal = (result.goal_id, result.goal_epoch)
        dt = None if self.timestamp is None else telemetry.timestamp - self.timestamp
        if goal != self.goal or (dt is not None and not
                0.5 * self.sample_seconds <= dt <= 1.5 * self.sample_seconds):
            self.values.clear()
        self.goal = goal
        self.timestamp = telemetry.timestamp
        self.values.append(values)
        if len(self.values) < self.steps:
            return None
        return [value for row in self.values for value in row]

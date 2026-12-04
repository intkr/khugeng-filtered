"""A learned softmax gate selects Hybrid E/H/R weights for every evaluated frame."""

import json
import math
from dataclasses import replace
from pathlib import Path

from ..config import HybridConfig
from .hybrid import HybridAlgorithm
from .learned_features import FEATURE_NAMES, feature_values


def dynamic_weights(artifact, values):
    standardized = [
        max(-5.0, min(5.0, (value - mean) / scale))
        for value, mean, scale in zip(values, artifact["mean"], artifact["scale"])
    ]
    logits = [bias + sum(w * value for w, value in zip(row, standardized))
              for row, bias in zip(artifact["gate_weights"], artifact["gate_bias"])]
    largest = max(logits)
    exponentials = [math.exp(value - largest) for value in logits]
    total = sum(exponentials)
    return [value / total for value in exponentials]


class DynamicWeightedAlgorithm(HybridAlgorithm):
    def __init__(self, config):
        path = Path(config.model_path)
        if not path.is_absolute():
            path = Path(__file__).resolve().parents[2] / path
        self.artifact = json.loads(path.read_text(encoding="utf-8"))
        artifact = self.artifact
        count = len(FEATURE_NAMES)
        if (artifact["version"] != 1 or artifact["method"] != "dynamic_weights"
                or artifact["feature_names"] != list(FEATURE_NAMES)):
            raise ValueError("Incompatible dynamic Lostness model")
        if (len(artifact["mean"]) != count or len(artifact["scale"]) != count
                or len(artifact["gate_weights"]) != 3 or len(artifact["gate_bias"]) != 3
                or any(len(row) != count for row in artifact["gate_weights"])):
            raise ValueError("Dynamic gate requires seven inputs and three weight outputs")
        numbers = [*artifact["mean"], *artifact["scale"], *artifact["gate_bias"],
                   *[value for row in artifact["gate_weights"] for value in row],
                   artifact["threshold"]]
        if (not all(math.isfinite(value) for value in numbers)
                or any(value <= 0 for value in artifact["scale"])
                or not 0 <= artifact["threshold"] <= 1):
            raise ValueError("Invalid dynamic model parameters")
        super().__init__(HybridConfig(**artifact["hybrid_config"]))

    def reset(self):
        super().reset()
        self._current_weights = None
        self._dynamic_result = None

    def update(self, telemetry, intent):
        if telemetry.sequence <= self._last_sequence or telemetry.timestamp <= self._last_timestamp:
            return self._dynamic_result or self._disabled_result()
        result = super().update(telemetry, intent)
        if not result.enabled:
            self._current_weights = None
            self._dynamic_result = result
            return result
        values = feature_values(self, telemetry)
        self._current_weights = dynamic_weights(self.artifact, values)
        score = math.sqrt(sum(w * value ** 2 for w, value in
                              zip(self._current_weights, values[:3])))
        self._dynamic_result = replace(result, lost_score=score,
                                       is_lost=score >= self.artifact["threshold"])
        return self._dynamic_result

    def get_current_weights(self):
        """Returns E/H/R weights for the latest enabled result, otherwise None."""
        return tuple(self._current_weights) if self._current_weights is not None else None

    def get_diagnostics(self):
        snapshot = super().get_diagnostics()
        if self._current_weights is not None and self._dynamic_result is not None:
            terms = []
            for name, weight in zip(("E", "H", "R"), self._current_weights):
                snapshot["weight_" + name] = weight
                snapshot["weighted_" + name] = weight * snapshot[name]
                snapshot["term_" + name] = weight * snapshot[name] ** 2
                terms.append(snapshot["term_" + name])
            snapshot["sum_of_terms"] = sum(terms)
            snapshot["score_preview"] = self._dynamic_result.lost_score
        return snapshot

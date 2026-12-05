"""Artifact-backed implementation shared by the public learned algorithms."""

import json
import math
from dataclasses import replace
from pathlib import Path

from ..config import HybridConfig
from .hybrid import HybridAlgorithm
from .learned_features import FEATURE_NAMES, FeatureHistory, feature_values


class LearnedModelAlgorithm(HybridAlgorithm):
    expected_methods = ()

    def __init__(self, config):
        path = Path(config.model_path)
        if not path.is_absolute():
            path = Path(__file__).resolve().parents[2] / path
        if path.suffix == ".json":
            self.artifact = json.loads(path.read_text(encoding="utf-8"))
        else:
            import joblib
            self.artifact = joblib.load(path)
        artifact = self.artifact
        if (artifact["version"] != 1 or artifact["method"] not in self.expected_methods
                or artifact["feature_names"] != list(FEATURE_NAMES)):
            raise ValueError("Incompatible Lostness model artifact")
        hybrid = HybridConfig(**artifact["hybrid_config"])
        if not 0 <= artifact["threshold"] <= 1:
            raise ValueError("Model threshold must be in [0, 1]")
        if (not isinstance(artifact["history_steps"], int) or artifact["history_steps"] < 1
                or not math.isfinite(artifact["sample_seconds"]) or artifact["sample_seconds"] <= 0):
            raise ValueError("Invalid model history settings")
        if artifact["method"] != "temporal_forest" and artifact["history_steps"] != 1:
            raise ValueError("Only temporal models can require history")
        if artifact["method"] == "weights":
            weights = artifact["weights"]
            if (len(weights) != 3 or any(not math.isfinite(w) or w < 0 for w in weights)
                    or not math.isclose(sum(weights), 1.0, abs_tol=1e-6)):
                raise ValueError("Model requires three nonnegative normalized weights")
        else:
            model = artifact["model"]
            if list(model.classes_) != [0, 1] or model.n_features_in_ != len(FEATURE_NAMES) * artifact["history_steps"]:
                raise ValueError("Classifier feature count or classes differ from contract")
        self.history = FeatureHistory(artifact["history_steps"], artifact["sample_seconds"])
        self._learned_result = None
        super().__init__(hybrid)

    def reset(self):
        super().reset()
        self.history.reset()
        self._learned_result = None

    def update(self, telemetry, intent):
        if telemetry.sequence <= self._last_sequence or telemetry.timestamp <= self._last_timestamp:
            return self._learned_result or self._disabled_result()
        result = super().update(telemetry, intent)
        if not result.enabled:
            self.history.reset()
            self._learned_result = result
            return result
        values = feature_values(self, telemetry)
        vector = self.history.add(telemetry, result, values)
        if vector is None:
            result = replace(result, enabled=False, lost_score=0.0, is_lost=False)
        else:
            if self.artifact["method"] == "weights":
                score = math.sqrt(sum(w * v * v for w, v in
                                      zip(self.artifact["weights"], values[:3])))
            else:
                model = self.artifact["model"]
                index = list(model.classes_).index(1)
                score = float(model.predict_proba([vector])[0][index])
            result = replace(result, lost_score=score,
                             is_lost=score >= self.artifact["threshold"])
        self._learned_result = result
        return result

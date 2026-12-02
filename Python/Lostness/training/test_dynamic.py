import json
import math
import tempfile
import unittest
from dataclasses import asdict
from pathlib import Path

import numpy as np
from scipy.optimize import check_grad

from ..app.algorithms.dynamic_weighted import DynamicWeightedAlgorithm, dynamic_weights
from ..app.algorithms.learned_features import FEATURE_NAMES
from ..app.config import DynamicWeightedConfig, HybridConfig
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3
from .train_dynamic import loss_and_gradient


def artifact():
    weights = [[0.0] * 7 for _ in range(3)]
    weights[0][5] = 1.0
    weights[1][5] = -1.0
    return {
        "version": 1, "method": "dynamic_weights", "feature_names": list(FEATURE_NAMES),
        "hybrid_config": asdict(HybridConfig()), "mean": [0.0] * 7, "scale": [1.0] * 7,
        "gate_weights": weights, "gate_bias": [math.log(w) for w in (.45, .4, .15)],
        "threshold": .5,
    }


class DynamicTests(unittest.TestCase):
    def test_context_changes_weights_without_changing_EHR(self):
        model = artifact()
        slow = dynamic_weights(model, [.4, .3, .2, 0, 0, 0, 0])
        fast = dynamic_weights(model, [.4, .3, .2, 0, 0, 5, 0])
        self.assertGreater(fast[0], slow[0])
        for vector in (slow, fast):
            self.assertAlmostEqual(sum(vector), 1)
            self.assertTrue(all(0 <= w <= 1 for w in vector))
        np.testing.assert_allclose(slow, [.45, .4, .15])

    def test_optimization_gradient(self):
        random = np.random.default_rng(42)
        parameters = random.normal(0, .1, 24)
        X = random.normal(size=(9, 7))
        squared = random.uniform(.01, 1, (9, 3))
        y = np.asarray([0, 1, 1, 0, 1, 0, 0, 1, 0])
        sample_weights = np.ones(9)
        args = (X, squared, y, sample_weights, .001)
        error = check_grad(lambda p: loss_and_gradient(p, *args)[0],
                           lambda p: loss_and_gradient(p, *args)[1], parameters)
        self.assertLess(error, 1e-6)

    def test_duplicate_goal_change_reset_and_diagnostics(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "dynamic.json"
            path.write_text(json.dumps(artifact()))
            algorithm = DynamicWeightedAlgorithm(DynamicWeightedConfig(str(path)))
            for i in range(10):
                frame = TelemetryFrame("s", i, float(i), Vec3(i*100, 0, 0),
                                       Vec3(100, 0, 0), 0, 0, None, {"goal": 1000+i*100})
                intent = IntentState("s", i, float(i), IntentMode.COMMITTED, "goal", 1)
                result = algorithm.update(frame, intent)
            self.assertTrue(result.enabled)
            weights = algorithm.get_current_weights()
            snapshot = algorithm.get_diagnostics()
            self.assertAlmostEqual(result.lost_score, snapshot["sum_of_terms"] ** .5)
            self.assertEqual(algorithm.update(frame, intent), result)
            self.assertEqual(algorithm.get_current_weights(), weights)
            new_frame = TelemetryFrame("s", 10, 10.0, Vec3(1000, 0, 0), Vec3(100, 0, 0),
                                       0, 0, None, {"new": 2000})
            new_intent = IntentState("s", 10, 10.0, IntentMode.COMMITTED, "new", 2)
            self.assertFalse(algorithm.update(new_frame, new_intent).enabled)
            self.assertIsNone(algorithm.get_current_weights())
            algorithm.reset()
            self.assertIsNone(algorithm.get_current_weights())


if __name__ == "__main__":
    unittest.main()

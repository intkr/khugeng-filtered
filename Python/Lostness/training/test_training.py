"""Temporary fixtures verify annotation pairing and training/runtime parity."""

import csv
import json
import tempfile
import unittest
from pathlib import Path

import joblib

from ..app.config import AlgorithmType, LearnedModelConfig, LostnessConfig
from ..app.runtime import LostnessRuntime
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3
from .prepare import prepare
from .train import train


def recording(directory, name):
    rows = []
    for i in range(90):
        # Normal approach followed by a continuous walk away from the goal.
        x = i * 100 if i < 35 else 3500 - (i - 35) * 100
        rows.append({
            "session_elapsed_seconds": i * 0.5, "current_objective_id": "Goal",
            "player_x_cm": x, "player_y_cm": 0, "player_z_cm": 0,
            "velocity_x_cm_s": 200 if i < 35 else -200,
            "velocity_y_cm_s": 0, "velocity_z_cm_s": 0,
            "camera_yaw_deg": 0, "camera_pitch_deg": 0,
            "nav_path_distance_cm": 10000 - x,
        })
    source, lost = directory / f"{name}.csv", directory / f"{name}_lost.csv"
    for path, contents in ((source, rows), (lost, rows[40:])):
        with path.open("w", newline="", encoding="utf-8") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(contents)
    return source, lost, rows


class TrainingTests(unittest.TestCase):
    def test_pairing_labels_and_legacy(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, lost, rows = recording(Path(temporary), "session")
            data = prepare(source, [lost], normal_outside_lost=True)
            self.assertEqual(data["samples"][39]["label"], 0)
            self.assertEqual(data["samples"][40]["label"], 1)
            # The start of the annotation does not restart feature warmup.
            self.assertTrue(data["samples"][40]["enabled"])
            unlabeled = prepare(source, [lost])
            self.assertIsNone(unlabeled["samples"][39]["label"])
            self.assertEqual(unlabeled["samples"][40]["label"], 1)
            with self.assertRaises(ValueError):
                prepare(source, [], normal_outside_lost=True)
            wrong = lost.read_text().replace("Goal", "WrongGoal")
            lost.write_text(wrong)
            with self.assertRaises(ValueError):
                prepare(source, [lost])

    def test_all_models_and_causal_runtime_parity(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            paths = []
            for index in range(4):
                source, lost, rows = recording(directory, str(index))
                data = prepare(source, [lost], normal_outside_lost=True)
                path = directory / f"{index}.json"
                path.write_text(json.dumps(data))
                paths.append(path)
            for method in ("weights", "logistic", "random_forest", "temporal_forest"):
                artifact, report = train(paths, method, 3, 42)
                self.assertFalse(set(report["train_recordings"]) & set(report["test_recordings"]))
                model_path = directory / ("model.json" if method == "weights" else "model.joblib")
                if method == "weights":
                    model_path.write_text(json.dumps(artifact))
                    kind, field = AlgorithmType.LEARNED_WEIGHTED, "learned_weighted"
                else:
                    joblib.dump(artifact, model_path)
                    kind = AlgorithmType.LEARNED_TEMPORAL if method == "temporal_forest" else AlgorithmType.LEARNED_CLASSIFIER
                    field = "learned_temporal" if method == "temporal_forest" else "learned_classifier"
                runtime = LostnessRuntime(LostnessConfig(algorithm=kind, **{
                    field: LearnedModelConfig(str(model_path))}))
                for i, row in enumerate(rows):
                    frame = TelemetryFrame("runtime", i, row["session_elapsed_seconds"],
                        Vec3(row["player_x_cm"], 0, 0), Vec3(row["velocity_x_cm_s"], 0, 0),
                        0, 0, None, {"Goal": row["nav_path_distance_cm"]})
                    intent = IntentState("runtime", i, frame.timestamp, IntentMode.COMMITTED, "Goal", 1)
                    result = runtime.update(frame, intent)
                    if result.enabled:
                        # Temporal history is oldest-to-current and never uses future frames.
                        count = artifact["history_steps"]
                        vector = [value for sample in data["samples"][i-count+1:i+1]
                                  for value in sample["features"]]
                        if method == "weights":
                            expected = sum(w*v*v for w, v in zip(artifact["weights"], vector[:3])) ** 0.5
                        else:
                            expected = artifact["model"].predict_proba([vector])[0][1]
                        self.assertAlmostEqual(result.lost_score, expected)
                self.assertTrue(result.enabled)
                self.assertEqual(runtime.update(frame, intent), result)
                runtime.reset("runtime")
                self.assertFalse(runtime.update(frame, intent).enabled)


if __name__ == "__main__":
    unittest.main()

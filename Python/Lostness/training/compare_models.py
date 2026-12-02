"""Compare Lostness rules and refitted models on identical held-out quest ticks."""

import argparse
from bisect import bisect_right
from dataclasses import asdict
import json
from pathlib import Path

import numpy as np

from ..app.algorithms.goal_progress import FEATURE_NAMES, GoalProgressAlgorithm, ProgressModel
from ..app.algorithms.hybrid import HybridAlgorithm
from ..app.algorithms.hybrid_accumulated import HybridAccumulatedAlgorithm
from ..app.algorithms.hybrid_power import HybridPowerAlgorithm
from ..app.algorithms.learned_features import FeatureHistory, feature_values
from ..app.algorithms.mock_weighted import MockWeightedAlgorithm
from ..app.config import HybridConfig, MockWeightedConfig
from . import train_dynamic, train_goal_progress
from .train import fit_and_score


def one_hz(samples):
    """Use the last observation at or before each tick, as in training.prepare."""
    times = [sample[2].timestamp for sample in samples]
    tick = times[0]
    previous = -1
    while tick <= times[-1] + 1e-9:
        index = bisect_right(times, tick + 1e-9) - 1
        if index != previous:
            yield samples[index]
            previous = index
        tick += 1.0


def collect(recordings, sample_seconds):
    rules = {name: [] for name in ("mock_weighted", "hybrid", "hybrid_accumulated", "hybrid_power")}
    quests, labels, features, histories, progress = [], [], [], [], []
    goal_counts = {}
    for samples in recordings:
        config = HybridConfig()
        hybrid = HybridAlgorithm(config)
        algorithms = (MockWeightedAlgorithm(MockWeightedConfig()), hybrid,
                      HybridAccumulatedAlgorithm(config), HybridPowerAlgorithm(config))
        history = FeatureHistory(5, sample_seconds)
        # Coefficients are fitted inside each fold. Only collect online features here.
        goal = GoalProgressAlgorithm(ProgressModel(0, (0,) * len(FEATURE_NAMES)))
        for quest, label, frame, intent in (one_hz(samples) if sample_seconds == 1 else samples):
            results = [algorithm.update(frame, intent) for algorithm in algorithms]
            goal.update(frame, intent)
            if intent.goal_id:
                goal_counts[quest] = goal_counts.get(quest, 0) + 1
            if not results[1].enabled:
                history.reset()
                continue
            values = feature_values(hybrid, frame)
            vector = history.add(frame, results[1], values)
            if vector is None or goal.features is None or not all(r.enabled for r in results):
                continue
            for column, result in zip(rules.values(), results):
                column.append(result.is_lost)
            quests.append(quest)
            labels.append(label)
            features.append(values)
            histories.append(vector)
            progress.append(goal.features)
    return (goal_counts, np.array(quests), np.array(labels, dtype=bool), np.array(features),
            np.array(histories), np.array(progress), rules)


def compare(recordings, sample_seconds):
    counts, quests, y, X, history, progress, rules = collect(recordings, sample_seconds)
    predictions = {name: np.array(values) for name, values in rules.items()}
    predictions["always_lost"] = np.ones(len(y), dtype=bool)
    reduced = progress.copy()
    for index, name in enumerate(FEATURE_NAMES):
        if name.startswith(("winding_", "stopped_fraction_")):
            reduced[:, index] = 0

    learned = ("weights", "dynamic_weights", "logistic", "random_forest", "temporal_forest",
               "goal_progress", "distance_and_turn")
    predictions.update({name: np.zeros(len(y), dtype=bool) for name in learned})
    for quest in np.unique(quests):
        test = quests == quest
        train = ~test
        if len(np.unique(y[train])) < 2:
            raise ValueError(f"Insufficient training classes when holding out {quest}")
        for name in ("weights", "logistic", "random_forest", "temporal_forest"):
            matrix = history if name == "temporal_forest" else X
            _, scores = fit_and_score(name, matrix[train], y[train], matrix[test], seed=42)
            predictions[name][test] = scores >= 0.5
        gate = train_dynamic.fit_model(X[train], y[train].astype(int),
                                       asdict(HybridConfig()), sample_seconds)
        scores, _ = train_dynamic.predict(gate, X[test])
        predictions["dynamic_weights"][test] = scores >= gate["threshold"]
        for name, matrix in (("goal_progress", progress), ("distance_and_turn", reduced)):
            model = train_goal_progress.fit(matrix[train], y[train], sample_seconds)
            predictions[name][test] = [model.score(row) >= 0.5 for row in matrix[test]]

    def summarize(mask):
        return {name: train_goal_progress.metrics(y[mask], pred[mask])
                for name, pred in predictions.items()}

    return {
        "goal_ticks": sum(counts.values()), "common_ticks": len(y), "common_lost": int(y.sum()),
        "pooled": summarize(np.ones(len(y), dtype=bool)),
        "quests": {quest: {"goal_ticks": count, "common_ticks": int(sum(quests == quest)),
                          "models": summarize(quests == quest) if np.any(quests == quest) else {}}
                   for quest, count in counts.items()},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recovered", type=Path)
    args = parser.parse_args()
    sessions = list(train_goal_progress.recordings(args.recovered))
    report = {rate: compare(sessions, period) for rate, period in (("recorded_10hz", .1), ("1hz", 1.0))}
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()

"""Fit a contextual E/H/R gate and evaluate by holding out whole quests."""

import argparse
import csv
import json
from pathlib import Path

import numpy as np
from scipy.optimize import minimize
from sklearn.metrics import balanced_accuracy_score, confusion_matrix, roc_auc_score

from ..app.algorithms.learned_features import FEATURE_NAMES
from .prepare import SAMPLE_SECONDS


def load_data(paths):
    features, labels, groups = [], [], []
    contract = None
    seen = set()
    for path in paths:
        data = json.loads(path.read_text(encoding="utf-8"))
        if data["version"] != 1 or data["legacy"] or data["feature_names"] != list(FEATURE_NAMES):
            raise ValueError(f"Incompatible prepared data: {path}")
        if data["source"] in seen:
            raise ValueError("Duplicate original recording")
        seen.add(data["source"])
        current = (data["hybrid_config"], data["sample_seconds"])
        if data["sample_seconds"] != SAMPLE_SECONDS:
            raise ValueError(f"{path}: expected 2 Hz training data; prepare the original recording again")
        if contract is not None and current != contract:
            raise ValueError("Feature configuration and sampling period must match")
        contract = current
        with Path(data["source"]).open(encoding="utf-8-sig", newline="") as handle:
            raw = list(csv.DictReader(handle))
        by_time = {}
        for row in raw:
            timestamp = float(row["session_elapsed_seconds"])
            if timestamp in by_time:
                raise ValueError("Duplicate timestamp within original recording")
            by_time[timestamp] = row
        for sample in data["samples"]:
            if not sample["enabled"] or sample["label"] is None:
                continue
            row = by_time[sample["timestamp"]]
            quest = row["current_quest_id"].strip()
            if not quest or row["current_objective_id"].strip() != sample["goal_id"]:
                raise ValueError("Enabled sample has missing or inconsistent quest context")
            if sample["label"] not in (0, 1):
                raise ValueError("Labels must be binary")
            features.append(sample["features"])
            labels.append(sample["label"])
            groups.append(quest)
    X, y, groups = np.asarray(features, dtype=float), np.asarray(labels, dtype=int), np.asarray(groups)
    if X.ndim != 2 or X.shape[1] != len(FEATURE_NAMES) or not np.isfinite(X).all():
        raise ValueError("Invalid training features")
    if set(y) != {0, 1}:
        raise ValueError("Normal and lost examples are both required")
    if np.any(X[:, :3] < 0) or np.any(X[:, :3] > 1):
        raise ValueError("E/H/R must lie in [0, 1]")
    return X, y, groups, contract


def loss_and_gradient(parameters, X, squared_metrics, labels, sample_weights, regularization):
    matrix = parameters[:21].reshape(3, 7)
    bias = parameters[21:]
    logits = X @ matrix.T + bias
    exponentials = np.exp(logits - logits.max(axis=1, keepdims=True))
    weights = exponentials / exponentials.sum(axis=1, keepdims=True)
    squared_score = (weights * squared_metrics).sum(axis=1)
    score = np.sqrt(np.maximum(squared_score, 1e-12))
    residual = score - labels
    loss = np.mean(sample_weights * residual ** 2) + regularization * np.mean(matrix ** 2)
    derivative = (sample_weights * residual / score)[:, None] * weights * (
        squared_metrics - squared_score[:, None]) / len(labels)
    gradient_matrix = derivative.T @ X + 2 * regularization * matrix / matrix.size
    return loss, np.concatenate((gradient_matrix.ravel(), derivative.sum(axis=0)))


def fit_model(X, y, hybrid_config, sample_seconds):
    mean, scale = X.mean(axis=0), X.std(axis=0)
    scale[scale < 1e-12] = 1.0
    standardized = np.clip((X - mean) / scale, -5, 5)
    counts = np.bincount(y, minlength=2)
    sample_weights = len(y) / (2 * counts[y])
    initial = np.concatenate((np.zeros(21), np.log([.45, .4, .15])))
    optimization = minimize(
        loss_and_gradient, initial,
        args=(standardized, X[:, :3] ** 2, y, sample_weights, .001),
        jac=True, method="L-BFGS-B", bounds=[(-6, 6)] * 24,
        options={"maxiter": 1000, "ftol": 1e-12},
    )
    if not optimization.success:
        raise RuntimeError(f"Dynamic weight training failed: {optimization.message}")
    return {
        "version": 1, "method": "dynamic_weights", "feature_names": list(FEATURE_NAMES),
        "hybrid_config": hybrid_config, "sample_seconds": sample_seconds, "threshold": .5,
        "mean": mean.tolist(), "scale": scale.tolist(),
        "gate_weights": optimization.x[:21].reshape(3, 7).tolist(),
        "gate_bias": optimization.x[21:].tolist(),
        "training_loss": float(optimization.fun), "iterations": int(optimization.nit),
        "training_settings": {"loss": "class-balanced Brier on RMS score",
                              "slope_regularization": .001, "input_clip": 5,
                              "initial_weights": [.45, .4, .15], "parameter_bound": 6},
    }


def predict(artifact, X):
    standardized = np.clip((X - artifact["mean"]) / artifact["scale"], -5, 5)
    logits = standardized @ np.asarray(artifact["gate_weights"]).T + artifact["gate_bias"]
    exponentials = np.exp(logits - logits.max(axis=1, keepdims=True))
    weights = exponentials / exponentials.sum(axis=1, keepdims=True)
    return np.sqrt((weights * X[:, :3] ** 2).sum(axis=1)), weights


def train(paths):
    X, y, groups, contract = load_data(paths)
    folds = []
    skipped = []
    expected, observed = [], []
    for quest in sorted(set(groups)):
        test = groups == quest
        if set(y[test]) != {0, 1} or set(y[~test]) != {0, 1}:
            skipped.append({"quest": quest, "reason": "Both partitions need normal and lost samples"})
            continue
        artifact = fit_model(X[~test], y[~test], *contract)
        scores, _ = predict(artifact, X[test])
        predictions = (scores >= .5).astype(int)
        folds.append({
            "held_out_quest": quest, "train_quests": sorted(set(groups[~test])),
            "train_rows": int((~test).sum()), "test_rows": int(test.sum()),
            "balanced_accuracy": float(balanced_accuracy_score(y[test], predictions)),
            "roc_auc": float(roc_auc_score(y[test], scores)),
            "confusion_matrix": confusion_matrix(y[test], predictions, labels=[0, 1]).tolist(),
        })
        expected.extend(y[test].tolist())
        observed.extend(scores.tolist())
    if not folds:
        raise ValueError("At least two quests with usable normal/lost examples are needed for evaluation")
    final = fit_model(X, y, *contract)
    _, weights = predict(final, X)
    final["fit_scope"] = "all eligible samples; evaluation fits hold out each entire quest"
    report = {
        "method": "dynamic_weights", "evaluation": "leave-one-quest-out within one participant",
        "folds": folds, "skipped_folds": skipped, "training_rows": len(y),
        "normal_rows": int((y == 0).sum()), "lost_rows": int((y == 1).sum()),
        "group_counts": {quest: int((groups == quest).sum()) for quest in sorted(set(groups))},
        "pooled_balanced_accuracy": float(balanced_accuracy_score(expected, np.asarray(observed) >= .5)),
        "pooled_roc_auc": float(roc_auc_score(expected, observed)),
        "weight_ranges_EHR": list(zip(weights.min(axis=0).tolist(), weights.max(axis=0).tolist())),
        "label_policy": "Backspace lost CSV membership; unmarked samples provisionally normal",
        "limitations": ["Same participant and map across folds",
                        "Quest groups are evaluated, lost segments are not treated as independent participants",
                        "Recorded quest objectives substitute for online Intent",
                        "RMS score remains bounded by the input E/H/R values"],
    }
    return final, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", required=True, nargs="+", type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    outputs = {args.out.resolve(), args.report.resolve()}
    if len(outputs) != 2 or outputs.intersection(path.resolve() for path in args.data):
        parser.error("Input, model and report paths must differ")
    artifact, report = train(args.data)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(artifact, indent=2, allow_nan=False), encoding="utf-8")
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
    print(json.dumps({"rows": report["training_rows"], "folds": len(report["folds"]),
                      "balanced_accuracy": report["pooled_balanced_accuracy"]}))


if __name__ == "__main__":
    main()

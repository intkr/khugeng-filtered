"""Train Lostness models with recording-group holdout evaluation."""

import argparse
import json
from pathlib import Path

import joblib
import numpy as np
import sklearn
from scipy.optimize import minimize
from sklearn.ensemble import RandomForestClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import balanced_accuracy_score, classification_report, confusion_matrix, roc_auc_score
from sklearn.model_selection import GroupShuffleSplit
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler

from ..app.algorithms.learned_features import FEATURE_NAMES, FeatureHistory
from ..app.types import LostnessResult, TelemetryFrame, Vec3
from .prepare import SAMPLE_SECONDS


def training_rows(paths, steps):
    X, y, groups = [], [], []
    contract = None
    seen_sources = set()
    for path in paths:
        data = json.loads(path.read_text(encoding="utf-8"))
        current = (data["hybrid_config"], data["sample_seconds"])
        if data["sample_seconds"] != SAMPLE_SECONDS:
            raise ValueError(f"{path}: expected 2 Hz training data; prepare the original recording again")
        if (data["version"] != 1 or data["legacy"] or
                data["feature_names"] != list(FEATURE_NAMES)):
            raise ValueError(f"{path}: incompatible or legacy dataset")
        if contract is not None and current != contract:
            raise ValueError("All recordings must use identical feature settings and sample rate")
        contract = current
        source = data["source"]
        if source in seen_sources:
            raise ValueError("The same recording appears more than once")
        seen_sources.add(source)
        history = FeatureHistory(steps, data["sample_seconds"])
        for row in data["samples"]:
            if not row["enabled"]:
                history.reset()
                continue
            frame = TelemetryFrame(data["session_id"], row["sequence"], row["timestamp"],
                                   Vec3(0, 0, 0), Vec3(0, 0, 0), 0, 0, None, {})
            result = LostnessResult(True, row["goal_id"], row["goal_epoch"], 0, False, False)
            vector = history.add(frame, result, row["features"])
            if vector is not None and row["label"] is not None:
                if row["label"] not in (0, 1):
                    raise ValueError("Labels must be 0 or 1")
                X.append(vector)
                y.append(row["label"])
                groups.append(source)
    if len(set(groups)) < 2:
        raise ValueError("Provide at least two labeled original recording sessions for holdout evaluation")
    X, y, groups = np.asarray(X), np.asarray(y), np.asarray(groups)
    if set(y) != {0, 1} or not np.isfinite(X).all():
        raise ValueError("Training needs finite features and both normal and lost samples")
    return X, y, groups, contract


def fit_and_score(method, X_train, y_train, X_test, seed):
    if method == "weights":
        squared = X_train[:, :3] ** 2
        fit = minimize(lambda w: np.mean((np.sqrt(np.maximum(squared @ w, 0)) - y_train) ** 2),
                       [0.45, 0.4, 0.15], bounds=[(0, 1)] * 3,
                       constraints=[{"type": "eq", "fun": lambda w: w.sum() - 1}], method="SLSQP")
        if not fit.success:
            raise RuntimeError(f"Weight fitting failed: {fit.message}")
        weights = np.clip(fit.x, 0, 1)
        weights /= weights.sum()
        return {"weights": weights.tolist()}, np.sqrt(np.maximum((X_test[:, :3] ** 2) @ weights, 0))
    else:
        if method == "logistic":
            model = make_pipeline(StandardScaler(), LogisticRegression(
                class_weight="balanced", max_iter=2000, random_state=seed))
        else:
            model = RandomForestClassifier(n_estimators=200, max_depth=10, min_samples_leaf=3,
                                           class_weight="balanced", random_state=seed, n_jobs=-1)
        model.fit(X_train, y_train)
        return {"model": model}, model.predict_proba(X_test)[:, list(model.classes_).index(1)]


def train(paths, method, steps, seed):
    if method != "temporal_forest":
        steps = 1
    if steps < 1:
        raise ValueError("history_steps must be positive")
    X, y, groups, contract = training_rows(paths, steps)
    # Overlapping windows from a recording always stay in one partition.
    splitter = GroupShuffleSplit(n_splits=30, test_size=0.25, random_state=seed)
    for train_indices, test_indices in splitter.split(X, y, groups):
        if set(y[train_indices]) == {0, 1} and set(y[test_indices]) == {0, 1}:
            break
    else:
        raise ValueError("Cannot form a recording holdout with both classes in each partition")
    fitted, scores = fit_and_score(method, X[train_indices], y[train_indices], X[test_indices], seed)
    artifact = {
        "version": 1, "method": method, "feature_names": list(FEATURE_NAMES),
        "hybrid_config": contract[0], "sample_seconds": contract[1],
        "history_steps": steps, "threshold": 0.5, "sklearn_version": sklearn.__version__, **fitted,
    }
    predictions = (scores >= artifact["threshold"]).astype(int)
    report = {
        "method": method, "history_steps": steps, "threshold": artifact["threshold"],
        "train_recordings": sorted(set(groups[train_indices])),
        "test_recordings": sorted(set(groups[test_indices])),
        "train_rows": len(train_indices), "test_rows": len(test_indices),
        "balanced_accuracy": balanced_accuracy_score(y[test_indices], predictions),
        "roc_auc": roc_auc_score(y[test_indices], scores),
        "confusion_matrix": confusion_matrix(y[test_indices], predictions, labels=[0, 1]).tolist(),
        "classification": classification_report(y[test_indices], predictions, zero_division=0, output_dict=True),
        "intent_source": "recorded_quest_objective",
    }
    return artifact, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", required=True, nargs="+", type=Path)
    parser.add_argument("--method", required=True,
                        choices=["weights", "logistic", "random_forest", "temporal_forest"])
    parser.add_argument("--history-steps", type=int, default=5)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    outputs = {args.out.resolve(), args.report.resolve()}
    if len(outputs) != 2 or outputs.intersection(p.resolve() for p in args.data):
        parser.error("Model, report and input dataset paths must differ")
    suffix = ".json" if args.method == "weights" else ".joblib"
    if args.out.suffix != suffix:
        parser.error(f"{args.method} artifacts require {suffix}")
    artifact, report = train(args.data, args.method, args.history_steps, args.seed)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    if args.method == "weights":
        args.out.write_text(json.dumps(artifact, indent=2, allow_nan=False), encoding="utf-8")
    else:
        joblib.dump(artifact, args.out)
    args.report.write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
    print(f"Held-out balanced accuracy: {report['balanced_accuracy']:.3f}")


if __name__ == "__main__":
    main()

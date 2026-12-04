"""Replay recovered telemetry, hold out entire quests, then fit the runtime model."""

import argparse
import csv
import json
from pathlib import Path

import numpy as np
from scipy.optimize import minimize
from scipy.special import expit

from ..app.algorithms.goal_progress import FEATURE_NAMES, MODEL_PATH, GoalProgressAlgorithm, ProgressModel
from ..app.algorithms.hybrid import HybridAlgorithm
from ..app.config import HybridConfig
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3
from .prepare import SAMPLE_SECONDS, sampled_indices


def read_csv(path):
    with path.open(newline="", encoding="utf-8-sig") as handle:
        yield from csv.DictReader(handle)


def key(row):
    return row["session_id"], int(row["sequence"])


def recordings(directory):
    manifest = json.loads((directory / "recovery_manifest.json").read_text(encoding="utf-8-sig"))
    if manifest["recording_date_kst"] != "2026-12-01":
        raise ValueError("Expected the 2026-12-01 KST recovered recordings")
    seen = set()
    for recording in manifest["sessions"]:
        full = directory / recording["source"]
        subset = full.with_stem(full.stem + "_lost")
        marked = {key(r) for r in read_csv(subset)} if subset.exists() else set()
        if len(marked) != recording["lost_rows"]:
            raise ValueError(f"Incomplete lost subset for {full.name}")
        samples = []
        previous_goal, epoch = None, 0
        count = 0
        for row in read_csv(full):
            identity = key(row)
            if identity in seen:
                raise ValueError(f"Duplicate frame {identity}")
            seen.add(identity)
            count += 1
            lost = identity in marked
            marked.discard(identity)
            if lost != (row["self_reported_lost"].lower() == "true"):
                raise ValueError(f"Inconsistent label for {identity}")
            session, sequence = identity
            now = float(row["session_elapsed_seconds"])
            quest, goal = row["current_quest_id"], row["current_objective_id"] or None
            if (quest, goal) != previous_goal:
                epoch += 1
                previous_goal = quest, goal
            distances = {}
            if goal and row["nav_path_status"] == "valid":
                distances[goal] = float(row["nav_path_distance_cm"])
            frame = TelemetryFrame(session, sequence, now,
                                   Vec3(*(float(row[f"player_{a}_cm"]) for a in "xyz")),
                                   Vec3(*(float(row[f"velocity_{a}_cm_s"]) for a in "xyz")),
                                   float(row["camera_yaw_deg"]), float(row["camera_pitch_deg"]),
                                   row["region_id"] or None, distances)
            mode = IntentMode.COMMITTED if goal else IntentMode.EXPLORING
            intent = IntentState(session, sequence, now, mode, goal, epoch)
            samples.append((quest, lost, frame, intent))
        if marked or count != recording["rows"]:
            raise ValueError(f"Manifest/subset does not match {full.name}")
        yield samples


def replay(directory):
    observations = []
    for samples in recordings(directory):
        algorithm = GoalProgressAlgorithm(ProgressModel(0, (0,) * len(FEATURE_NAMES)))
        baseline = HybridAlgorithm(HybridConfig())
        for index in sampled_indices([row[2].timestamp for row in samples]):
            quest, lost, frame, intent = samples[index]
            algorithm.update(frame, intent)
            hybrid = baseline.update(frame, intent)
            if intent.goal_id:
                observations.append((quest, lost, algorithm.features, hybrid))
    return observations


def fit(X, y, sample_seconds=SAMPLE_SECONDS):
    # Adjacent samples are highly correlated. Use roughly one unit of
    # training weight per second; the scorer itself runs on every accepted tick.
    counts = np.bincount(y.astype(int), minlength=2)
    if 0 in counts:
        raise ValueError("Both lost and unmarked samples are needed in each training fold")
    weights = sample_seconds * len(y) / (2 * counts[y.astype(int)])

    def objective(params):
        coef = params[1:]
        logits = params[0] + X @ coef
        residual = weights * (expit(logits) - y)
        loss = weights @ (np.logaddexp(0, logits) - y * logits) + 0.5 * (coef @ coef)
        return loss, np.r_[residual.sum(), X.T @ residual + coef]

    # All else equal, faster approach should never increase lostness, and
    # backtracking/turning should never lower it. A pause can have either sign.
    bounds = [(None, None)]
    for name in FEATURE_NAMES:
        if name.startswith("route_progress"):
            bounds.append((None, 0))
        elif name.startswith("stopped"):
            bounds.append((None, None))
        else:
            bounds.append((0, None))
    result = minimize(objective, np.zeros(len(bounds)), method="L-BFGS-B",
                      jac=True, bounds=bounds, options={"maxiter": 500, "ftol": 1e-12})
    if not result.success:
        raise ValueError(f"Goal progress training failed: {result.message}")
    return ProgressModel(float(result.x[0]), tuple(result.x[1:].tolist()))


def metrics(y, predicted):
    tp = int(np.sum(y & predicted))
    tn = int(np.sum(~y & ~predicted))
    fp = int(np.sum(~y & predicted))
    fn = int(np.sum(y & ~predicted))
    recall = tp / (tp + fn) if tp + fn else None
    specificity = tn / (tn + fp) if tn + fp else None
    return dict(n=len(y), accuracy=(tp + tn) / len(y),
                balanced_accuracy=(recall + specificity) / 2 if recall is not None and specificity is not None else None,
                precision=tp / (tp + fp) if tp + fp else None, recall=recall,
                tn=tn, fp=fp, fn=fn, tp=tp)


def evaluate(rows):
    groups = np.array([row[0] for row in rows])
    y = np.array([row[1] for row in rows], dtype=bool)
    ready = np.array([row[2] is not None for row in rows])
    hybrid_ready = np.array([row[3].enabled for row in rows])
    common = ready & hybrid_ready
    hybrid = np.array([row[3].is_lost for row in rows])
    X = np.array([row[2] if row[2] is not None else (0,) * len(FEATURE_NAMES) for row in rows])
    held_out = np.zeros(len(y), dtype=bool)
    folds = {}
    for quest in sorted(set(groups)):
        train = (groups != quest) & ready
        test = (groups == quest) & ready
        model = fit(X[train], y[train])
        held_out[test] = [model.score(x) >= 0.5 for x in X[test]]
        shared = (groups == quest) & common
        folds[str(quest)] = metrics(y[shared], held_out[shared]) if shared.any() else None
    report = dict(goal_frames=len(y), lost_frames=int(y.sum()), enabled=int(ready.sum()),
                  hybrid_enabled=int(hybrid_ready.sum()), folds=folds,
                  goal_progress=metrics(y[common], held_out[common]),
                  hybrid=metrics(y[common], hybrid[common]),
                  always_lost=metrics(y[common], np.ones(common.sum(), dtype=bool)),
                  all_goal_frames=dict(goal_progress=metrics(y, held_out), hybrid=metrics(y, hybrid)))
    return report, fit(X[ready], y[ready])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recovered", type=Path)
    parser.add_argument("--write-model", action="store_true", help="replace the bundled runtime model")
    args = parser.parse_args()
    report, model = evaluate(replay(args.recovered))
    print(json.dumps(report, indent=2, allow_nan=False))
    if args.write_model:
        artifact = dict(version=1, features=FEATURE_NAMES, sample_seconds=SAMPLE_SECONDS,
                        intercept=model.intercept, weights=model.weights)
        MODEL_PATH.write_text(json.dumps(artifact, indent=2, allow_nan=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()

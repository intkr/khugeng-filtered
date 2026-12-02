"""Evaluate the frozen Goal Progress model and both earlier baselines at the server's 1 Hz."""

import argparse
import csv
import json
import math
from bisect import bisect_right
from collections import Counter
from pathlib import Path

from ..app.config import AlgorithmType, LostnessConfig
from ..app.runtime import LostnessRuntime
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3


def read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def frame_key(row):
    return row["session_id"], int(row["sequence"])


def load_recording(path):
    if path.stem.endswith("_lost"):
        raise ValueError("Pass the full recording, not its lost subset")
    rows = read_rows(path)
    if not rows or len({row["session_id"] for row in rows}) != 1:
        raise ValueError("Expected one nonempty session per full CSV")
    subset = path.with_stem(path.stem + "_lost")
    marked_rows = read_rows(subset) if subset.exists() else []
    marked = {frame_key(row) for row in marked_rows}
    reported = {frame_key(row) for row in rows if row["self_reported_lost"].lower() == "true"}
    if len(marked) != len(marked_rows) or marked != reported:
        raise ValueError(f"Lost subset missing or inconsistent: {subset}")

    samples = []
    previous_goal, epoch = None, 0
    for row in rows:
        session, sequence = frame_key(row)
        now = float(row["session_elapsed_seconds"])
        if not math.isfinite(now) or (samples and
                (now <= samples[-1][0].timestamp or sequence <= samples[-1][0].sequence)):
            raise ValueError("Recording must have increasing time and sequence")
        goal = row["current_objective_id"] or None
        identity = row["current_quest_id"], goal
        if identity != previous_goal:
            epoch += 1
            previous_goal = identity
        distances = {}
        if goal and row["nav_path_status"] == "valid":
            distances[goal] = float(row["nav_path_distance_cm"])
        frame = TelemetryFrame(session, sequence, now,
                               Vec3(*(float(row[f"player_{axis}_cm"]) for axis in "xyz")),
                               Vec3(*(float(row[f"velocity_{axis}_cm_s"]) for axis in "xyz")),
                               float(row["camera_yaw_deg"]), float(row["camera_pitch_deg"]),
                               row["region_id"] or None, distances)
        mode = IntentMode.COMMITTED if goal else IntentMode.EXPLORING
        intent = IntentState(session, sequence, now, mode, goal, epoch)
        segment = int(row["lost_segment_id"])
        if segment < 0 or (segment > 0) != ((session, sequence) in marked):
            raise ValueError(f"Inconsistent lost segment at sequence {sequence}")
        samples.append((frame, intent, segment))
    return samples


def one_hz(samples):
    times = [frame.timestamp for frame, _, _ in samples]
    tick, previous = times[0], -1
    while tick <= times[-1] + 1e-9:
        index = bisect_right(times, tick + 1e-9) - 1
        if index != previous:
            yield samples[index]
            previous = index
        tick += 1


def summarize(predictions):
    counts = Counter((segment > 0, predicted) for _, _, segment, predicted in predictions)
    tp, fn = counts[True, True], counts[True, False]
    fp, tn = counts[False, True], counts[False, False]
    recall = tp / (tp + fn) if tp + fn else None
    fpr = fp / (tn + fp) if tn + fp else None
    hits = set()
    start = previous = previous_time = None
    for now, epoch, segment, predicted in predictions:
        group = epoch, segment
        if not segment or not predicted:
            start = None
        elif start is None or previous != group or now - previous_time > 1.5:
            start = now
        if start is not None and now - start >= 3:
            hits.add(segment)
        previous, previous_time = group, now
    return dict(tp=tp, fn=fn, fp=fp, tn=tn,
                accuracy=(tp + tn) / len(predictions) if predictions else None,
                balanced_accuracy=(recall + 1 - fpr) / 2 if recall is not None and fpr is not None else None,
                lost_recall=recall, off_alert_rate=fpr, detected_segments=sorted(hits))


def compare(path):
    samples = load_recording(path)
    models = {kind.value: LostnessRuntime(LostnessConfig(algorithm=kind)) for kind in
              (AlgorithmType.GOAL_PROGRESS, AlgorithmType.HYBRID, AlgorithmType.MOCK_WEIGHTED)}
    predictions = {name: [] for name in models}
    goal_ticks = common = 0
    for frame, intent, segment in one_hz(samples):
        results = {name: runtime.update(frame, intent) for name, runtime in models.items()}
        goal_ticks += int(intent.goal_id is not None)
        if all(result.enabled for result in results.values()):
            common += 1
            for name, result in results.items():
                predictions[name].append((frame.timestamp, intent.goal_epoch, segment, result.is_lost))
    return dict(session=samples[0][0].session_id, goal_ticks=goal_ticks, common_ticks=common,
                labeled_segments=sorted({segment for _, _, segment in samples if segment}),
                models={name: summarize(values) for name, values in predictions.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, help="full telemetry CSV; its paired _lost.csv is read alongside it")
    print(json.dumps(compare(parser.parse_args().csv), indent=2, allow_nan=False))

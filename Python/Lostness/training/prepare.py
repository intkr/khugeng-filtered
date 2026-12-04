"""Replay a full telemetry CSV, labeling samples by membership in paired lost CSVs."""

import argparse
import bisect
import csv
import json
import math
from dataclasses import asdict
from pathlib import Path

from ..app.algorithms.hybrid import HybridAlgorithm
from ..app.algorithms.learned_features import FEATURE_NAMES, feature_values
from ..app.config import HybridConfig
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3

TIME_COLUMN = "session_elapsed_seconds"
SAMPLE_SECONDS = 0.5
SPEED_COLUMNS = [f"velocity_{axis}_cm_s" for axis in "xyz"]
REQUIRED = [TIME_COLUMN, "current_objective_id", "camera_yaw_deg", "camera_pitch_deg",
            *[f"player_{axis}_cm" for axis in "xyz"]]


def number(row, name):
    value = float(row[name])
    if not math.isfinite(value):
        raise ValueError(f"{name} must be finite")
    return value


def read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as handle:
        reader = csv.DictReader(handle)
        missing = set(REQUIRED) - set(reader.fieldnames or [])
        if missing:
            raise ValueError(f"{path}: missing columns {sorted(missing)}")
        rows = list(reader)
    if not rows:
        raise ValueError(f"{path}: empty telemetry CSV")
    times = [number(row, TIME_COLUMN) for row in rows]
    if any(b <= a for a, b in zip(times, times[1:])):
        raise ValueError(f"{path}: timestamps must be strictly increasing within one session")
    return rows, times


def lost_membership(rows, times, lost_paths):
    """Match original samples, not cropped-window features or independent sessions."""
    marked = set()
    for path in lost_paths:
        lost_rows, lost_times = read_rows(path)
        for row, timestamp in zip(lost_rows, lost_times):
            index = bisect.bisect_left(times, timestamp)
            if index >= len(times) or times[index] != timestamp:
                raise ValueError(f"{path}: time {timestamp} is absent from original CSV")
            # Detect an accidentally paired recording, including reset clocks.
            if set(row) != set(rows[index]):
                raise ValueError(f"{path}: original and lost CSV columns differ")
            for column in row:
                if row[column] != rows[index][column]:
                    raise ValueError(f"{path}: {column} differs from original at {timestamp}")
            marked.add(index)
    return marked


def sampled_indices(times, sample_seconds=SAMPLE_SECONDS):
    if not math.isfinite(sample_seconds) or sample_seconds <= 0:
        raise ValueError("sample_seconds must be positive")
    target = times[0]
    previous = -1
    while target <= times[-1] + 1e-9:
        index = bisect.bisect_right(times, target + 1e-9) - 1
        if index != previous:
            yield index
            previous = index
        target += sample_seconds


def prepare(source, lost_paths, *, normal_outside_lost=False, sample_seconds=SAMPLE_SECONDS,
            legacy=False, hybrid_config=None):
    rows, times = read_rows(source)
    if source.resolve() in {p.resolve() for p in lost_paths}:
        raise ValueError("Full CSV and lost CSV must be distinct files")
    marked = lost_membership(rows, times, lost_paths)
    if normal_outside_lost and not lost_paths:
        raise ValueError("normal_outside_lost requires paired lost CSVs")

    has_speed = all(column in rows[0] for column in SPEED_COLUMNS)
    partial_speed = any(column in rows[0] for column in SPEED_COLUMNS)
    if partial_speed and not has_speed:
        raise ValueError(f"Speed requires all three columns: {SPEED_COLUMNS}")
    has_nav = "nav_path_distance_cm" in rows[0]
    if not legacy and (not has_speed or not has_nav):
        raise ValueError("Training requires velocity_x/y/z_cm_s and nav_path_distance_cm. "
                         "Use --legacy only to inspect historical recordings.")
    if not has_nav and "objective_distance_cm" not in rows[0]:
        raise ValueError("No distance column")

    config = hybrid_config or HybridConfig()
    algorithm = HybridAlgorithm(config)
    previous_goal = None
    epoch = 0
    samples = []
    for sequence, index in enumerate(sampled_indices(times, sample_seconds)):
        row = rows[index]
        timestamp = times[index]
        goal = row["current_objective_id"].strip() or None
        if goal != previous_goal:
            epoch += 1
            previous_goal = goal
        position = Vec3(*(number(row, f"player_{axis}_cm") for axis in "xyz"))
        if has_speed:
            velocity = Vec3(*(number(row, column) for column in SPEED_COLUMNS))
        elif index:
            dt = timestamp - times[index - 1]
            velocity = Vec3(*((number(row, f"player_{axis}_cm") -
                              number(rows[index - 1], f"player_{axis}_cm")) / dt for axis in "xyz"))
        else:
            velocity = Vec3(0.0, 0.0, 0.0)
        distance = number(row, "nav_path_distance_cm" if has_nav else "objective_distance_cm")
        frame = TelemetryFrame(source.stem, sequence, timestamp, position, velocity,
                               number(row, "camera_yaw_deg"), number(row, "camera_pitch_deg"),
                               None, {goal: distance} if goal and distance >= 0 else {})
        intent = IntentState(source.stem, sequence, timestamp,
                             IntentMode.COMMITTED if goal else IntentMode.EXPLORING, goal, epoch)
        result = algorithm.update(frame, intent)
        label = 1 if index in marked else (0 if normal_outside_lost else None)
        samples.append({
            "sequence": sequence, "timestamp": timestamp, "goal_id": goal, "goal_epoch": epoch,
            "enabled": result.enabled, "label": label,
            "features": feature_values(algorithm, frame) if result.enabled else None,
        })
    return {
        "version": 1, "session_id": source.stem, "source": str(source.resolve()),
        "lost_sources": [str(p.resolve()) for p in lost_paths],
        "feature_names": list(FEATURE_NAMES), "hybrid_config": asdict(config),
        "sample_seconds": sample_seconds,
        "legacy": not has_speed or not has_nav,
        "normal_outside_lost": normal_outside_lost,
        "intent_source": "recorded_quest_objective",
        "raw_rows": len(rows), "lost_raw_rows": len(marked), "samples": samples,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", required=True, type=Path)
    parser.add_argument("--lost-csv", nargs="*", default=[], type=Path)
    parser.add_argument("--normal-outside-lost", action="store_true",
                        help="Confirm all unmarked samples in this full session are normal")
    parser.add_argument("--sample-seconds", type=float, default=SAMPLE_SECONDS)
    parser.add_argument("--legacy", action="store_true", help="Historical CSV inspection only")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    inputs = [args.csv, *args.lost_csv]
    if args.out.resolve() in {p.resolve() for p in inputs}:
        parser.error("Output must differ from input CSVs")
    data = prepare(args.csv, args.lost_csv, normal_outside_lost=args.normal_outside_lost,
                   sample_seconds=args.sample_seconds, legacy=args.legacy)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(data, ensure_ascii=False, allow_nan=False), encoding="utf-8")
    enabled = sum(row["enabled"] for row in data["samples"])
    print(f"Prepared {len(data['samples'])} samples; {enabled} enabled; "
          f"{data['lost_raw_rows']} raw rows matched to lost recordings; legacy={data['legacy']}")


if __name__ == "__main__":
    main()

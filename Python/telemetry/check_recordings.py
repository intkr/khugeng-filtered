"""Read-only recording QA. Python standard library only; never assigns intent labels."""
import argparse
import csv
import json
import math
from pathlib import Path


def read_rows(path, required):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        missing = set(required) - set(reader.fieldnames or [])
        if missing:
            raise ValueError(f"missing columns: {sorted(missing)}")
        rows = list(reader)
    if any(None in row or any(value is None for value in row.values()) for row in rows):
        raise ValueError("incomplete or extra CSV fields")
    return rows


def number(value):
    result = float(value)
    if not math.isfinite(result):
        raise ValueError(f"non-finite value: {value}")
    return result


def check_recording(path, gap_seconds=1.0):
    path = Path(path)
    suffix = path.name.removeprefix("telemetry_").removesuffix(".csv")
    events_path = path.with_name(f"quest_events_{suffix}.csv")
    metadata_path = path.with_name(f"session_{suffix}.json")
    report = {"file": str(path), "errors": [], "warnings": [], "metrics": {}}
    errors, warnings, metrics = report["errors"], report["warnings"], report["metrics"]
    required = ("session_elapsed_seconds", "player_x_cm", "player_y_cm", "player_z_cm",
                "objective_distance_cm", "nav_path_distance_cm", "current_objective_id",
                "camera_pitch_deg", "camera_yaw_deg", "camera_roll_deg", "total_distance_cm")
    try:
        rows = read_rows(path, required)
        times = [number(row["session_elapsed_seconds"]) for row in rows]
        for row in rows:
            for column in required:
                if column != "current_objective_id":
                    number(row[column])
        if any(t < 0 for t in times) or any(b <= a for a, b in zip(times, times[1:])):
            errors.append("sample timestamps must be nonnegative and strictly increasing")
        if any(number(b["total_distance_cm"]) < number(a["total_distance_cm"])
               for a, b in zip(rows, rows[1:])):
            errors.append("total distance decreased within a session")
    except (OSError, ValueError, csv.Error) as exc:
        errors.append(f"cannot read samples: {exc}")
        return report
    if not rows:
        errors.append("no recorded samples")
    metrics["samples"] = len(rows)
    metrics["duration_seconds"] = times[-1] - times[0] if times else 0
    objective_rows = [row for row in rows if row["current_objective_id"].strip()]
    invalid_nav = sum(number(row["nav_path_distance_cm"]) < 0 for row in objective_rows)
    metrics["navigation_failure_ratio"] = invalid_nav / len(objective_rows) if objective_rows else None
    if invalid_nav:
        warnings.append(f"navigation unavailable in {invalid_nav}/{len(objective_rows)} objective samples")
    missing_ids = sum(not row["current_objective_id"].strip() and number(row["objective_distance_cm"]) >= 0 for row in rows)
    metrics["missing_objective_id_samples"] = missing_ids
    if missing_ids:
        warnings.append(f"{missing_ids} samples have a distance but no objective ID")

    events, pauses = [], []
    if events_path.exists():
        try:
            events = read_rows(events_path, ("session_elapsed_seconds", "event"))
            pause = None
            previous = -1.0
            for event in events:
                t = number(event["session_elapsed_seconds"])
                if t < 0 or t < previous:
                    raise ValueError("event timestamps must be nonnegative and ordered")
                previous = t
                name = event["event"]
                if name == "recording_paused":
                    if pause is not None:
                        raise ValueError("nested pause")
                    pause = t
                elif name == "recording_resumed":
                    if pause is None:
                        raise ValueError("resume without pause")
                    pauses.append((pause, t))
                    pause = None
                elif name == "recording_stopped" and pause is not None:
                    pauses.append((pause, t))
                    pause = None
            if pause is not None:
                pauses.append((pause, math.inf))
            if any(start <= t < end for t in times for start, end in pauses):
                errors.append("samples were recorded during a pause")
        except (OSError, ValueError, csv.Error) as exc:
            errors.append(f"cannot read events: {exc}")
    else:
        warnings.append("companion quest events file is missing")
    metrics["events"] = len(events)
    # Subtract known paused time from gaps instead of hiding a whole gap that spans a pause.
    gaps = []
    for a, b in zip(times, times[1:]):
        paused = sum(max(0, min(b, end) - max(a, start)) for start, end in pauses)
        active_gap = b - a - paused
        if active_gap > gap_seconds:
            gaps.append({"from": a, "to": b, "unpaused_seconds": round(active_gap, 3)})
    metrics["unexpected_gaps"] = gaps
    metrics["pause_count"] = len(pauses)
    if gaps:
        warnings.append(f"{len(gaps)} recording gaps exceed {gap_seconds}s outside known pauses")
    if metadata_path.exists():
        try:
            metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
            if not isinstance(metadata, dict):
                raise ValueError("metadata must be an object")
            metrics["session_id"] = metadata.get("session_id")
            for key in ("participant_id", "scenario_id", "experiment_version"):
                if not metadata.get(key) or metadata[key] == "unversioned":
                    warnings.append(f"session metadata {key} is unset")
            if metadata.get("status") != "completed":
                warnings.append(f"session is not finalized: {metadata.get('status')}")
            if metadata.get("telemetry_file") != path.name or metadata.get("events_file") != events_path.name:
                errors.append("metadata refers to different recording files")
            if metadata.get("sample_count") != len(rows) or metadata.get("event_count") != len(events):
                warnings.append("metadata row counts differ from files (recording active or interrupted)")
        except (OSError, ValueError) as exc:
            errors.append(f"cannot read metadata: {exc}")
    else:
        warnings.append("session metadata is missing (legacy recording)")
    return report


def main():
    parser = argparse.ArgumentParser(description="Check telemetry recordings without changing them")
    parser.add_argument("path", type=Path, help="telemetry CSV or directory")
    parser.add_argument("--gap-seconds", type=float, default=1.0)
    parser.add_argument("--out", type=Path, help="optional JSON report")
    parser.add_argument("--strict", action="store_true", help="also fail on warnings")
    args = parser.parse_args()
    if not math.isfinite(args.gap_seconds) or args.gap_seconds <= 0:
        parser.error("--gap-seconds must be positive and finite")
    paths = sorted(args.path.glob("telemetry_*.csv")) if args.path.is_dir() else [args.path]
    if not paths:
        parser.error("no telemetry CSV files found")
    reports = [check_recording(path, args.gap_seconds) for path in paths]
    for report in reports:
        print(f"{report['file']}: {len(report['errors'])} errors, {len(report['warnings'])} warnings")
        for kind in ("errors", "warnings"):
            for message in report[kind]:
                print(f"  {kind}: {message}")
    if args.out:
        if args.out.resolve() in {path.resolve() for path in paths} or args.out.name.startswith(("telemetry_", "quest_events_", "session_")):
            parser.error("report output must not overwrite a recording or its companions")
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(reports, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return int(any(r["errors"] or (args.strict and r["warnings"]) for r in reports))


if __name__ == "__main__":
    raise SystemExit(main())

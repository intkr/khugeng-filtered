#!/usr/bin/env python3
"""
의도 모델 학습용 피처 전처리 (오프라인)

피처 계산은 하지 않는다. CSV를 서버와 같은 TelemetryFrame 흐름으로 재생하고
app/features.py의 compute_features()를 호출해 결과를 저장하는 래퍼다.

  CSV 읽기 → sample_rate_hz(1Hz)로 다운샘플링 → frame을 순서대로 window에 추가
  → compute_features(window, goal_id, GoalContext) → 피처 테이블 저장

입력 CSV (한 행 = 수집 tick 1개, 5~10Hz). 단위는 Telemetry와 같이 cm, cm/s, deg, s.
  필수: timestamp, pos_x, pos_y, pos_z, vel_x, vel_y, vel_z,
        cam_yaw, cam_pitch, region_id, poi_<POI id>_cm (POI마다 1개, 예: poi_Tower_cm)
  선택: goal_id      현재 확정 Goal. 비었거나 없으면 EXPLORING(None)으로 본다.
                     값이 바뀌면 서버의 change_goal()처럼 window를 비운다.
        intent_label 라벨 (feature_spec.json의 labels 중 하나). 행마다 마지막 frame의 라벨을 쓴다.
  Unreal 텔레메트리 내보내기(telemetry_*.csv, session_elapsed_seconds 컬럼이 있으면)는 위 컬럼으로 바꿔 읽는다.
        timestamp ← session_elapsed_seconds, pos_* ← player_*_cm, cam_* ← camera_*_deg,
        vel_* ← 위치 차분 / 시간 차분, region_id ← "Unknown",
        poi_<current_objective_id>_cm ← objective_distance_cm, goal_id ← current_objective_id

출력 CSV (한 행 = 1Hz frame 1개에서 본 window 1개)
  session_id, sequence, timestamp, goal_id, window_span_sec, n_frames, [intent_label], <features...>

사용 예 (model_server 폴더에서)
  python training/preprocess_features.py --csv logs/P01_T01.csv --out features/P01_T01.csv
  python training/preprocess_features.py --data-dir logs --out features/all.csv
"""

import argparse
import sys
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))   # model_server를 import 경로에 추가
from app import features                                          # noqa: E402
from app.schemas import TelemetryFrame                            # noqa: E402

REQUIRED_COLS = ["timestamp", "pos_x", "pos_y", "pos_z", "vel_x", "vel_y", "vel_z",
                 "cam_yaw", "cam_pitch", "region_id"]
POI_PREFIX, POI_SUFFIX = "poi_", "_cm"


def _from_telemetry_export(df: pd.DataFrame) -> pd.DataFrame:
    """Unreal 텔레메트리 내보내기 형식 → 위 입력 CSV 컬럼"""
    t = df["session_elapsed_seconds"].astype(float)
    out = pd.DataFrame({"timestamp": t})
    for a in "xyz":
        p = df[f"player_{a}_cm"].astype(float)
        out[f"pos_{a}"] = p
        out[f"vel_{a}"] = (p.diff() / t.diff()).fillna(0.0)
    out["cam_yaw"] = df["camera_yaw_deg"]
    out["cam_pitch"] = df["camera_pitch_deg"]
    out["region_id"] = "Unknown"
    obj = df["current_objective_id"]
    for pid in obj.dropna().unique():           # 현재 objective인 행에만 거리, 나머지는 NaN
        out[f"{POI_PREFIX}{pid}{POI_SUFFIX}"] = df["objective_distance_cm"].where(obj == pid)
    out["goal_id"] = obj
    return out


def load_csv(path: Path) -> pd.DataFrame:
    df = pd.read_csv(path)
    if "session_elapsed_seconds" in df.columns:
        df = _from_telemetry_export(df)
    missing = [c for c in REQUIRED_COLS if c not in df.columns]
    if missing:
        raise ValueError(f"{path}: 필요한 컬럼이 없음 {missing}")
    if not poi_columns(df):
        raise ValueError(f"{path}: {POI_PREFIX}<id>{POI_SUFFIX} 형식의 POI 거리 컬럼이 없음")
    return df.sort_values("timestamp").reset_index(drop=True)


def poi_columns(df: pd.DataFrame) -> dict[str, str]:
    """컬럼 이름 → POI id"""
    return {c: c[len(POI_PREFIX):-len(POI_SUFFIX)] for c in df.columns
            if c.startswith(POI_PREFIX) and c.endswith(POI_SUFFIX)}


def downsample(df: pd.DataFrame, rate_hz: float) -> pd.DataFrame:
    """주기마다 그 시점 직전의 마지막 tick을 고른다 (Unreal 타이머가 1초마다 현재 상태를 보내는 것과 같음)."""
    t = df["timestamp"].to_numpy(float)
    targets = np.arange(t[0], t[-1] + 1e-9, 1.0 / rate_hz)
    idx = np.unique(np.searchsorted(t, targets + 1e-9, side="right") - 1)
    return df.iloc[idx].reset_index(drop=True)


def _opt_str(v) -> str | None:
    return None if pd.isna(v) or str(v).strip() == "" else str(v)


def row_to_frame(row, seq: int, session_id: str, pois: dict[str, str]) -> TelemetryFrame:
    """CSV 한 행 → TelemetryFrame (서버가 받는 것과 같은 형식)"""
    return TelemetryFrame(
        session_id=session_id,
        sequence=seq,
        timestamp=float(row["timestamp"]),
        position={"x": row["pos_x"], "y": row["pos_y"], "z": row["pos_z"]},
        velocity_cm_s={"x": row["vel_x"], "y": row["vel_y"], "z": row["vel_z"]},
        camera_yaw=float(row["cam_yaw"]),
        camera_pitch=float(row["cam_pitch"]),
        region_id=str(row["region_id"]),
        poi_nav_distance_cm={pid: float(row[c]) for c, pid in pois.items() if not pd.isna(row[c])},
    )


def process_session(path: Path, session_id: str) -> pd.DataFrame:
    df = downsample(load_csv(path), features.SAMPLE_RATE_HZ)
    pois = poi_columns(df)
    has_goal = "goal_id" in df.columns
    has_label = "intent_label" in df.columns

    rows, window, cur_goal = [], [], None
    ctx = features.GoalContext()                # Goal 시작 시점 (서버 Session.goal_ctx와 동일)
    for seq, (_, r) in enumerate(df.iterrows(), start=1):
        frame = row_to_frame(r, seq, session_id, pois)
        goal = _opt_str(r["goal_id"]) if has_goal else None
        if goal != cur_goal:                    # Goal 변경 → 기존 window 폐기 (서버 change_goal과 동일)
            window, cur_goal = [], goal
            ctx.reset()
        window = features.recent(window + [frame])
        ctx.update(frame, goal)

        row = {
            "session_id": session_id,
            "sequence": seq,
            "timestamp": frame.timestamp,
            "goal_id": goal,
            "window_span_sec": window[-1].timestamp - window[0].timestamp,
            "n_frames": len(window),
        }
        if has_label:
            row["intent_label"] = _opt_str(r["intent_label"])
        row.update(features.compute_features(window, goal, ctx))
        rows.append(row)
    return pd.DataFrame(rows)


def main():
    ap = argparse.ArgumentParser(description="의도 모델 학습용 피처 전처리 (app/features.py 호출)")
    ap.add_argument("--csv", type=Path, help="세션 CSV 1개")
    ap.add_argument("--session", help="session_id (기본: 파일 이름)")
    ap.add_argument("--data-dir", type=Path, help="폴더 안의 *.csv 일괄 처리 (session_id = 파일 이름)")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    if args.data_dir:
        jobs = [(p, p.stem) for p in sorted(args.data_dir.glob("*.csv"))]
    elif args.csv:
        jobs = [(args.csv, args.session or args.csv.stem)]
    else:
        ap.error("--csv 또는 --data-dir 중 하나는 필요합니다")

    out = [process_session(p, sid) for p, sid in jobs]
    result = pd.concat(out, ignore_index=True) if out else pd.DataFrame()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    result.to_csv(args.out, index=False)
    print(f"{len(jobs)}개 세션 → {len(result)}개 window, 피처 {len(features.FEATURE_NAMES)}개 → {args.out}")


if __name__ == "__main__":
    main()

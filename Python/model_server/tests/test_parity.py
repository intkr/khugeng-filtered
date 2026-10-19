# tests/test_parity.py (R24)
# 같은 CSV에서 오프라인 경로(preprocess_features.process_session)와 서버 경로(Session)의 B 피처가 같은지 확인한다.
#
# 서버 쪽 Goal은 CSV goal_id로 고정한다. Goal이 바뀌는 tick은 add(frame) → change_goal() → current_features()
# 순서로 구동해 오프라인의 "window를 비우고 현재 frame부터 다시 쌓기"와 맞춘다.
# 실제 model 모드는 이 tick에서 변경 전 window·Goal로 먼저 예측한 뒤 change_goal()을 호출하므로,
# Goal 변경 tick 1개의 피처만 오프라인과 다르다 (다음 tick부터는 같음). 학습 데이터는 오프라인 기준을 따른다.
from pathlib import Path

import numpy as np
import pandas as pd
import pytest

from app import features
from app.session import Session
from training import preprocess_features as pf

ROOT = Path(__file__).resolve().parent.parent
RECORDED = ROOT / "logs" / "telemetry_20261007_070639.csv"


def synthetic_csv(path: Path) -> Path:
    """5Hz, 40초. 0~25초 Tower로 이동(중간에 region 왕복·두리번), 25초부터 Goal을 Ruins로 바꿔 이동"""
    rows = []
    for i in range(201):
        t = i / 5.0
        to_ruins = t >= 25.0
        vx, vy = (150.0, 0.0) if not to_ruins else (0.0, 120.0)
        x = 150.0 * min(t, 25.0)
        y = 120.0 * max(t - 25.0, 0.0)
        rows.append({
            "timestamp": t, "pos_x": x, "pos_y": y, "pos_z": 0.0,
            "vel_x": vx, "vel_y": vy, "vel_z": 0.0,
            "cam_yaw": 40.0 * np.sin(t), "cam_pitch": 0.0,
            "region_id": "AB"[int(t // 4) % 2] if not to_ruins else "C",
            "poi_Tower_cm": 5000.0 - x + y,
            "poi_Ruins_cm": 6000.0 - y - 0.5 * x,
            "goal_id": "Ruins" if to_ruins else "Tower",
        })
    pd.DataFrame(rows).to_csv(path, index=False)
    return path


def server_features(path: Path, session_id: str) -> pd.DataFrame:
    df = pf.downsample(pf.load_csv(path), features.SAMPLE_RATE_HZ)
    pois = pf.poi_columns(df)
    s, cur, rows = Session(session_id), None, []
    try:
        for seq, (_, r) in enumerate(df.iterrows(), start=1):
            frame = pf.row_to_frame(r, seq, session_id, pois)
            goal = pf._opt_str(r["goal_id"])
            s.add(frame)
            if goal != cur:
                s.change_goal(goal)
                cur = goal
            rows.append({"sequence": seq, "n_frames": len(s.window),
                         "window_span_sec": s.window[-1].timestamp - s.window[0].timestamp,
                         **s.current_features()})
    finally:
        s.lostness.close()
    return pd.DataFrame(rows)


@pytest.mark.parametrize("source", ["recorded", "synthetic"])
def test_offline_matches_server(source, tmp_path):
    path = RECORDED if source == "recorded" else synthetic_csv(tmp_path / "synthetic.csv")
    offline = pf.process_session(path, "PARITY")
    server = server_features(path, "PARITY")

    assert len(offline) == len(server) > 20
    assert (offline["sequence"].to_numpy() == server["sequence"].to_numpy()).all()
    assert (offline["n_frames"].to_numpy() == server["n_frames"].to_numpy()).all()
    cols = ["window_span_sec", *features.FEATURE_NAMES]
    for c in cols:
        np.testing.assert_allclose(offline[c].to_numpy(float), server[c].to_numpy(float),
                                   rtol=1e-9, atol=1e-9, err_msg=c)


def test_synthetic_exercises_new_features(tmp_path):
    """합성 로그에서는 녹화 로그에서 0으로 고정되는 피처도 값이 나와야 비교가 의미 있다"""
    offline = pf.process_session(synthetic_csv(tmp_path / "synthetic.csv"), "PARITY")
    for c in ["region_change_count", "revisit_count", "other_poi_approach_rate",
              "yaw_reversal_count", "goal_progress_ratio"]:
        assert (offline[c] != 0).any(), c
    assert offline["goal_elapsed_sec"].max() > features.WINDOW_SEC   # ctx가 window보다 오래 유지됨

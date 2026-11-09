#!/usr/bin/env python3
"""
mockup Intent 모델 생성 → models/intent_rf.joblib

통신 테스트용이다. 임의의 피처와 임의의 라벨로 RF를 학습하므로 예측에 의미는 없고,
feature_spec.json의 features 개수·순서를 입력으로 받아 labels 중 하나를 출력하는 것만 보장한다.
실제 모델은 train_rf.py로 교체한다.

  python training/make_mock_model.py
"""

import json
from pathlib import Path

import joblib
import numpy as np
from sklearn.ensemble import RandomForestClassifier

ROOT = Path(__file__).resolve().parent.parent
SPEC = json.loads((ROOT / "feature_spec.json").read_text(encoding="utf-8"))

# 피처별 대략적인 값 범위 (임의 데이터 생성용)
RANGES = {
    "progress_rate": (-600.0, 600.0),
    "progress_rate_short": (-600.0, 600.0),
    "no_progress_sec": (0.0, 20.0),
    "backtrack_ratio": (0.0, 1.0),
    "goal_progress_ratio": (-1.0, 1.0),
    "goal_elapsed_sec": (0.0, 300.0),
    "speed_mean": (0.0, 600.0),
    "speed_cv": (0.0, 2.0),
    "stop_ratio": (0.0, 1.0),
    "path_straightness": (0.0, 1.0),
    "heading_change_deg": (0.0, 1500.0),
    "yaw_scan_deg": (0.0, 1500.0),
    "yaw_scan_short": (0.0, 600.0),
    "yaw_reversal_count": (0.0, 10.0),
    "revisit_count": (0.0, 5.0),
    "region_change_count": (0.0, 10.0),
    "other_poi_approach_rate": (-600.0, 600.0),
}


def main():
    rng = np.random.default_rng(0)
    n = 500
    X = np.column_stack([rng.uniform(*RANGES[name], n) for name in SPEC["features"]])
    y = rng.choice(SPEC["labels"], n)

    model = RandomForestClassifier(n_estimators=20, max_depth=4, random_state=0).fit(X, y)
    out = ROOT / "models" / SPEC["model"]
    out.parent.mkdir(exist_ok=True)
    joblib.dump(model, out)
    print(f"mockup 모델 저장 → {out}  classes={list(model.classes_)}")


if __name__ == "__main__":
    main()

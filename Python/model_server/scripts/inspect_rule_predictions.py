#!/usr/bin/env python3
"""
규칙 기반 Intent 예측의 발동 패턴 확인 (파일럿 참가자 전용, 평가 지표는 계산하지 않음)

  CSV → training/preprocess_features.process_session (load_csv → 1Hz → compute_features)
  → 행 순서대로 RuleBasedPredictor.predict (goal_id가 바뀌면 reset, 서버 change_goal과 동일)
  → 라벨별 발동 구간(같은 라벨이 연속된 run) 개수·지속시간 분포 출력

참가자 ID는 파일명 접두사로 고른다: P01_T01.csv, P01.csv → P01

사용 예 (model_server 폴더에서)
  python scripts/inspect_rule_predictions.py --participants P01 P02
  python scripts/inspect_rule_predictions.py --data-dir logs --participants P01 --config my_rule.json
"""

import argparse
import statistics
import sys
from pathlib import Path

import pandas as pd

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))                                     # model_server를 import 경로에 추가
from app import features                                          # noqa: E402
from app.rule_predictor import RuleBasedPredictor, DEFAULT_CONFIG  # noqa: E402
from training.preprocess_features import process_session          # noqa: E402

DT = 1.0 / features.SAMPLE_RATE_HZ                                # 1Hz tick 하나의 길이 (s)


def participant_files(data_dir: Path, pid: str) -> list[Path]:
    return sorted(p for p in data_dir.glob("*.csv")
                  if p.stem == pid or p.name.startswith(f"{pid}_"))


def predict_session(table, predictor: RuleBasedPredictor) -> list[tuple[float, str]]:
    out, cur_goal = [], object()
    for _, r in table.iterrows():
        goal = None if pd.isna(r["goal_id"]) else r["goal_id"]   # NaN != NaN이라 매 tick 리셋되는 것 방지
        if goal != cur_goal:                    # Goal 변경 → 디바운스 초기화
            predictor.reset()
            cur_goal = goal
        feats = {name: r[name] for name in features.FEATURE_NAMES}
        out.append((float(r["timestamp"]), predictor.predict(feats)))
    return out


def runs(preds: list[tuple[float, str]]) -> list[tuple[str, float, float, int]]:
    """(label, 시작 ts, 마지막 tick ts, tick 수) 목록. 지속시간은 tick 수 × DT로 센다."""
    res = []
    for ts, label in preds:
        if res and res[-1][0] == label:
            res[-1][2] = ts
            res[-1][3] += 1
        else:
            res.append([label, ts, ts, 1])
    return [tuple(r) for r in res]


def report(name: str, preds: list[tuple[float, str]]):
    rs = runs(preds)
    total = len(preds) * DT
    print(f"\n== {name}: {len(preds)} tick, {total:.0f}s")
    for label in features.SPEC["labels"]:
        durs = [n * DT for l, _, _, n in rs if l == label]
        if not durs:
            print(f"  {label:<20} 구간 0개")
            continue
        print(f"  {label:<20} 구간 {len(durs)}개  지속(s) min {min(durs):.0f} / median "
              f"{statistics.median(durs):.0f} / max {max(durs):.0f} / 합 {sum(durs):.0f} "
              f"({100 * sum(durs) / total:.1f}%)")
    for l, s, e, n in rs:
        if l == "INTENTIONAL_DETOUR":
            print(f"    DETOUR {s:8.1f}s ~ {e:8.1f}s ({n * DT:.0f}s)")


def main():
    ap = argparse.ArgumentParser(description="규칙 기반 Intent 발동 패턴 확인 (파일럿 참가자만)")
    ap.add_argument("--participants", nargs="+", required=True, help="참가자 ID (파일명 접두사, 예: P01)")
    ap.add_argument("--data-dir", type=Path, default=ROOT / "logs")
    ap.add_argument("--config", type=Path, default=DEFAULT_CONFIG)
    args = ap.parse_args()

    base = RuleBasedPredictor(args.config)
    found = False
    for pid in args.participants:
        files = participant_files(args.data_dir, pid)
        if not files:
            print(f"[{pid}] {args.data_dir}에 파일 없음 ({pid}_*.csv 또는 {pid}.csv)")
            continue
        found = True
        all_preds = []
        for path in files:
            preds = predict_session(process_session(path, path.stem), base.for_session())
            report(f"{pid} / {path.name}", preds)
            all_preds.append(preds)
        if len(files) > 1:                       # 참가자 합계 (파일 경계에서 run을 잇지 않도록 따로 센 뒤 합침)
            print(f"\n== {pid} 합계: 파일 {len(files)}개, "
                  f"{sum(len(p) for p in all_preds) * DT:.0f}s, DETOUR 구간 "
                  f"{sum(1 for p in all_preds for l, *_ in runs(p) if l == 'INTENTIONAL_DETOUR')}개")
    if not found:
        sys.exit(1)


if __name__ == "__main__":
    main()

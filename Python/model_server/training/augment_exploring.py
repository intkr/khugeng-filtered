#!/usr/bin/env python3
"""
배회 세션 증강 (오프라인)

Saved/Telemetry/EXPLORING/ 의 세션을 원본 단위로 증강한다.
  1) label_sessions.assign_labels()로 행마다 intent_label을 먼저 붙인다 (배회 보고, 직진 등).
  2) 라벨이 붙은 행을 augment_telemetry.augment_export()로 증강한다.
     증강은 행 라벨 열을 그대로 두므로 복사본의 라벨은 원본 행을 따른다.
  3) 복사본을 피처로 계산한다.

augment_telemetry.py와 다른 점
  - 라벨은 COMMITTED 고정이 아니라 행 단위 매핑 결과다.
  - 보호 피처 검사(배회 신호가 늘면 폐기)는 적용하지 않는다. 배회 세션은 배회 신호가 있어야 하므로
    그 검사는 의미가 없다. 대신 복사본의 라벨 비율이 원본과 얼마나 다른지 요약으로 출력한다.

출력
  features/augmented_exploring.csv       피처 CSV (intent_label, player_id=원본 세션, aug_id=0은 원본)
  features/augmented_exploring_canonical/  복사본별 입력 CSV (검사용)

사용 예 (model_server 폴더에서)
  python training/augment_exploring.py
  python training/augment_exploring.py --copies 50 --seed 0
  python training/train_rf.py --features features/augmented_exploring.csv --group-by player
"""

import argparse
import sys
from pathlib import Path

import numpy as np
import pandas as pd

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import augment_telemetry as A        # noqa: E402  (augment_export, MODEL_ROOT 경로 설정)
import label_sessions as L           # noqa: E402  (assign_labels, free_roam_intervals, pre)
from app import features             # noqa: E402

DEFAULT_EXPLORING_DIR = L.DEFAULT_TELEMETRY_DIR / "EXPLORING"


def to_labeled_canonical(export_df: pd.DataFrame, out_path: Path) -> Path:
    """행 라벨을 가진 내보내기 DataFrame → preprocess 입력 CSV (라벨 열 유지)."""
    canon = L.pre._from_telemetry_export(export_df)
    canon["intent_label"] = export_df["intent_label"].to_numpy()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    canon.to_csv(out_path, index=False)
    return out_path


def main():
    ap = argparse.ArgumentParser(description="배회 세션 증강 → 피처 CSV (행 라벨 유지)")
    ap.add_argument("--telemetry-dir", type=Path, default=DEFAULT_EXPLORING_DIR,
                    help="증강할 세션이 있는 폴더 (하위 폴더까지 읽음)")
    ap.add_argument("--out", type=Path, default=L.MODEL_ROOT / "features" / "augmented_exploring.csv")
    ap.add_argument("--copies", type=int, default=50, help="세션 1개당 복사본 수")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--lag-margin-sec", type=float, default=L.LAG_MARGIN_SEC)
    ap.add_argument("--lost-is-exploring", action="store_true",
                    help="Backspace 보고 행을 시나리오 조건과 관계없이 모두 EXPLORING으로 본다")
    ap.add_argument("--simple-labels", action="store_true",
                    help="Backspace 보고 = EXPLORING, 나머지 모든 행 = COMMITTED (단순 규칙)")
    args = ap.parse_args()

    files = sorted(p for p in args.telemetry_dir.rglob("telemetry_*.csv") if not p.stem.endswith("_lost"))
    if not files:
        sys.exit(f"telemetry_*.csv 파일이 없습니다: {args.telemetry_dir}")

    rng = np.random.default_rng(args.seed)
    canon_dir = args.out.parent / "augmented_exploring_canonical"
    frames = []

    for path in files:
        stem = path.stem
        suffix = stem[len("telemetry_"):]
        roam = L.free_roam_intervals(path.parent / f"quest_events_{suffix}.csv")
        labeled = L.assign_labels(pd.read_csv(path), args.lag_margin_sec, roam,
                                  args.lost_is_exploring, args.simple_labels)

        orig_csv = to_labeled_canonical(labeled, canon_dir / f"{stem}__orig.csv")
        orig = L.pre.process_session(orig_csv, stem)
        orig["player_id"] = stem
        orig["aug_id"] = 0
        frames.append(orig)

        for k in range(1, args.copies + 1):
            sid = f"{stem}__aug{k:03d}"
            aug = A.augment_export(labeled, rng)                 # 행 라벨 열은 그대로 유지된다
            csv = to_labeled_canonical(aug, canon_dir / f"{sid}.csv")
            copy = L.pre.process_session(csv, sid)
            copy["player_id"] = stem
            copy["aug_id"] = k
            frames.append(copy)

        labeled_orig = orig["intent_label"].dropna().value_counts().to_dict()
        print(f"{path.name}: 원본 window {len(orig)}개, 라벨 {labeled_orig}, 복사본 {args.copies}개 생성")

    result = pd.concat(frames, ignore_index=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    result.to_csv(args.out, index=False)

    # 요약: 원본 vs 복사본의 라벨 분포와 주요 피처 평균
    labeled_rows = result.dropna(subset=["intent_label"])
    orig_part = labeled_rows[labeled_rows["aug_id"] == 0]
    aug_part = labeled_rows[labeled_rows["aug_id"] > 0]
    print(f"\n피처 CSV: {args.out}  (행 {len(result)}개, 라벨 있음 {len(labeled_rows)}개)")
    print("원본 라벨 분포:", orig_part["intent_label"].value_counts().to_dict())
    n_aug = max(aug_part["aug_id"].nunique(), 1)
    print("복사본 라벨 분포 (복사본당 평균):",
          {k: round(v / (n_aug), 1) for k, v in aug_part["intent_label"].value_counts().to_dict().items()})
    names = features.FEATURE_NAMES
    summary = pd.DataFrame({
        "orig_mean": orig_part[names].mean(), "aug_mean": aug_part[names].mean(),
        "orig_std": orig_part[names].std(), "aug_std": aug_part[names].std(),
    }).round(3)
    print("\n피처 요약 (라벨 있는 행, 원본 vs 증강):")
    print(summary.to_string())


if __name__ == "__main__":
    main()

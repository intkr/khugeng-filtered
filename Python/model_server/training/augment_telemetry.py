#!/usr/bin/env python3
"""
직진(COMMITTED) 텔레메트리 증강 (오프라인, 초안)

Saved/Telemetry/telemetry_*.csv (Unreal 내보내기, 모두 직진 세션)를 원본 단위로 증강해
피처 CSV를 만든다. 증강은 Unreal 내보내기 값에 적용하고, 이후 변환과 피처 계산은
preprocess_features.py와 app/features.py의 기존 로직을 그대로 쓴다.

  원본 CSV → 노이즈/시간 변형 → 내보내기 형식 유지 → (preprocess와 같은 변환) → 피처 계산

원칙
  - 라벨은 모두 COMMITTED다. 배회(EXPLORING) 특성을 만드는 변형은 하지 않는다.
  - 보호 피처(배회 신호)가 원본보다 커지는 복사본은 폐기한다 (PROTECTED_TOLERANCE).
  - 원본 세션 하나가 한 그룹이다. 학습 분할이 복사본을 원본과 섞지 않도록 player_id = 원본 파일명을 쓴다.
  - 원본(aug_id=0)도 결과에 포함한다.

출력
  features/augmented_committed.csv       피처 CSV (train_rf.py 입력으로 사용 가능)
  features/augmented_canonical/*.csv     복사본별 입력 CSV (검사용)

사용 예 (model_server 폴더에서)
  python training/augment_telemetry.py
  python training/augment_telemetry.py --copies 20 --seed 1
  python training/train_rf.py --features features/augmented_committed.csv   # EXPLORING 데이터가 있어야 평가됨
"""

import argparse
import sys
from pathlib import Path

import numpy as np
import pandas as pd

MODEL_ROOT = Path(__file__).resolve().parent.parent            # Python/model_server
REPO_ROOT = Path(__file__).resolve().parents[3]                # khugeng
sys.path.insert(0, str(MODEL_ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))       # preprocess_features import용

import preprocess_features as pre                              # noqa: E402  (변환 + process_session 재사용)
from app import features                                       # noqa: E402

DEFAULT_TELEMETRY_DIR = REPO_ROOT / "Saved" / "Telemetry"
LABEL = "COMMITTED"

# ---- 증강 강도 (초안 수치. 실제 세션의 위치·yaw 변화량을 보고 조정) ----
COPIES_PER_SESSION = 10
MAX_TRIES = 5                    # 보호 피처 검사에 걸리면 같은 원본에서 다시 뽑는 횟수
SEED = 0
SPEED_SCALE_RANGE = (0.9, 1.1)   # 보행 속도 배율 (시간축 스케일)
POS_NOISE_CM = 1.0               # 위치 저주파 잡음 진폭. 속도 jitter가 STOP_SPEED_CM_S(10)보다 작게 유지
POS_NOISE_TAU_S = 2.0            # 위치 잡음의 시간 척도 (클수록 천천히 변함)
YAW_NOISE_DEG = 1.0              # 카메라 yaw 저주파 잡음 진폭. YAW_EPS_DEG(5) 미만의 tick 변화로 유지
YAW_NOISE_TAU_S = 1.0
GOAL_DIST_NOISE_CM = 3.0         # 목표 거리 측정 흔들림 (white). PROGRESS_EPS_CM(25)보다 작게 유지
DROP_RATE = 0.05                 # 틱 누락 비율 (느린 프레임 흉내). 첫/마지막 tick은 유지

# 보호 피처: 증강본 평균이 원본 평균 + tolerance를 넘으면 그 복사본을 폐기한다.
PROTECTED_TOLERANCE = {
    "backtrack_ratio": 0.03,
    "no_progress_sec": 1.0,
    "yaw_reversal_count": 0.2,
    "revisit_count": 0.0,
    "region_change_count": 0.0,
    "other_poi_approach_rate": 0.0,
}


def smooth_noise(n: int, sigma: float, tau_samples: float, rng: np.random.Generator) -> np.ndarray:
    """가우시안 커널로 평활한 잡음. 표준편차를 sigma에 맞춘다. 시간 축 인접 tick끼리 값이 비슷하다."""
    half = max(1, int(3 * tau_samples))
    if sigma <= 0 or n <= 2 * half + 1:
        return np.zeros(n)
    k = np.arange(-half, half + 1)
    kernel = np.exp(-0.5 * (k / max(tau_samples, 1e-9)) ** 2)
    y = np.convolve(rng.standard_normal(n), kernel, mode="same")
    s = y.std()
    return y * (sigma / s) if s > 0 else np.zeros(n)


def augment_export(raw: pd.DataFrame, rng: np.random.Generator) -> pd.DataFrame:
    """Unreal 내보내기 형식 DataFrame 하나 → 증강된 복사본 (같은 열 구조)."""
    df = raw.copy()
    t = df["session_elapsed_seconds"].to_numpy(float)
    n = len(df)
    rate = (n - 1) / max(t[-1] - t[0], 1e-6)                    # tick/s, 시간 척도를 tick 수로 바꾸는 데 사용

    # 1) 보행 속도 변화: 위치는 그대로 두고 시간축만 스케일 → 속도·진행률이 같은 비율로 변함
    s = rng.uniform(*SPEED_SCALE_RANGE)
    df["session_elapsed_seconds"] = t[0] + (t - t[0]) / s

    # 2) 위치 저주파 잡음: 속도는 여기서 차분으로 다시 계산되므로 잡음이 작아야 한다
    for axis in "xyz":
        col = f"player_{axis}_cm"
        df[col] = df[col].to_numpy(float) + smooth_noise(n, POS_NOISE_CM, POS_NOISE_TAU_S * rate, rng)

    # 3) 카메라 yaw 저주파 잡음 (pitch/roll은 피처에 쓰이지 않아 건드리지 않음)
    df["camera_yaw_deg"] = df["camera_yaw_deg"].to_numpy(float) + smooth_noise(
        n, YAW_NOISE_DEG, YAW_NOISE_TAU_S * rate, rng)

    # 4) 목표 거리 측정 흔들림. -1(목표 없음)은 건드리지 않는다
    d = df["objective_distance_cm"].to_numpy(float)
    jitter = rng.normal(0.0, GOAL_DIST_NOISE_CM, n)
    df["objective_distance_cm"] = np.where(d >= 0, np.maximum(d + jitter, 0.0), d)

    # 5) 틱 누락 (첫/마지막 tick은 유지해서 세션 길이를 보존)
    keep = rng.random(n) >= DROP_RATE
    keep[0] = keep[-1] = True
    return df[keep].reset_index(drop=True)


def to_canonical(export_df: pd.DataFrame, out_path: Path) -> Path:
    """내보내기 DataFrame → preprocess 입력 형식 CSV (라벨 포함). 변환 로직은 preprocess의 함수를 그대로 쓴다."""
    canon = pre._from_telemetry_export(export_df)
    canon["intent_label"] = LABEL
    out_path.parent.mkdir(parents=True, exist_ok=True)
    canon.to_csv(out_path, index=False)
    return out_path


def protected_violations(copy_feats: pd.DataFrame, orig_feats: pd.DataFrame) -> list[str]:
    """복사본 평균이 원본보다 '더 헤맨 것처럼' 보이면 해당 피처 이름을 돌려준다."""
    return [name for name, tol in PROTECTED_TOLERANCE.items()
            if copy_feats[name].mean() > orig_feats[name].mean() + tol]


def process_one(csv_path: Path, session_id: str, player_id: str, aug_id: int) -> pd.DataFrame:
    feats = pre.process_session(csv_path, session_id)
    feats["player_id"] = player_id          # 학습 그룹 = 원본 세션 (train_rf 기본 그룹 규칙과 무관)
    feats["aug_id"] = aug_id
    return feats


def main():
    ap = argparse.ArgumentParser(description="직진 텔레메트리 증강 → 피처 CSV")
    ap.add_argument("--telemetry-dir", type=Path, default=DEFAULT_TELEMETRY_DIR)
    ap.add_argument("--out", type=Path, default=MODEL_ROOT / "features" / "augmented_committed.csv")
    ap.add_argument("--copies", type=int, default=COPIES_PER_SESSION, help="원본 1개당 복사본 수")
    ap.add_argument("--seed", type=int, default=SEED)
    args = ap.parse_args()

    # 'telemetry_*.csv'만 사용한다. labels_/quest_events_ 와 lost 구간 파일은 제외한다.
    files = sorted(p for p in args.telemetry_dir.glob("telemetry_*.csv") if not p.stem.endswith("_lost"))
    if not files:
        sys.exit(f"telemetry_*.csv 파일이 없습니다: {args.telemetry_dir}")

    rng = np.random.default_rng(args.seed)
    canon_dir = args.out.parent / "augmented_canonical"
    frames, rejected_reasons, skipped = [], {}, 0

    for path in files:
        raw = pd.read_csv(path)
        orig_csv = to_canonical(raw, canon_dir / f"{path.stem}__orig.csv")
        orig = process_one(orig_csv, path.stem, path.stem, aug_id=0)
        frames.append(orig)
        accepted = 0

        for k in range(1, args.copies + 1):
            sid = f"{path.stem}__aug{k:03d}"
            for _ in range(MAX_TRIES):
                aug_csv = to_canonical(augment_export(raw, rng), canon_dir / f"{sid}.csv")
                copy = process_one(aug_csv, sid, path.stem, aug_id=k)
                bad = protected_violations(copy, orig)
                if not bad:
                    frames.append(copy)
                    accepted += 1
                    break
                for name in bad:
                    rejected_reasons[name] = rejected_reasons.get(name, 0) + 1
            else:
                skipped += 1

        print(f"{path.name}: 원본 window {len(orig)}개, 복사본 {accepted}/{args.copies} 채택")

    result = pd.concat(frames, ignore_index=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    result.to_csv(args.out, index=False)

    print(f"\n저장: {args.out}  (행 {len(result)}개, 원본 {len(files)}개 세션)")
    print(f"폐기된 복사본: {skipped}개 / 폐기 사유(피처별 횟수): {rejected_reasons or '없음'}")

    # 원본 vs 증강본 피처 요약 (증강이 분포를 얼마나 바꿨는지 확인용)
    names = features.FEATURE_NAMES
    orig_all = result[result["aug_id"] == 0][names]
    aug_all = result[result["aug_id"] > 0][names]
    summary = pd.DataFrame({
        "orig_mean": orig_all.mean(), "aug_mean": aug_all.mean(),
        "orig_std": orig_all.std(), "aug_std": aug_all.std(),
    }).round(3)
    print("\n피처 요약 (원본 vs 증강):")
    print(summary.to_string())


if __name__ == "__main__":
    main()

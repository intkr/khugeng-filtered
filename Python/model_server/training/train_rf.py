#!/usr/bin/env python3
"""
실제 Intent 모델 학습 → models/intent_rf.joblib + feature_spec.json

입력은 preprocess_features.py가 만든 피처 CSV다. 피처 계산은 하지 않고, 피처 이름·순서와 라벨은
feature_spec.json에서 읽는다. 따라서 원본 로그 형식이나 피처 계산식이 바뀌어도 이 파일은 그대로 둔다.

학습·평가 절차는 Signals of Struggle (Ali & Thue, AIIDE 2025) 5.3~5.4절을 따른다.
  피처 CSV 읽기 → 라벨 있는 행만 선택 → 플레이어별 라벨 균형(down-sampling)
  → Leave-one-player-out 교차검증: fold마다 GridSearchCV(ROC AUC)로 튜닝 → 테스트 플레이어 AUC
  → fold AUC 평균 → 전체 데이터로 GridSearch 후 최종 학습 → 모델 저장 + feature_spec.json version 증가

  - 플레이어: player_id 컬럼이 있으면 사용, 없으면 session_id의 첫 "_" 앞 (P01_T01 → P01)
  - 테스트 fold: 두 라벨을 모두 가진 플레이어만 (라벨이 하나뿐인 플레이어는 학습에만 사용)
  - AUC 양성 클래스: feature_spec.json labels의 두 번째 값 (INTENTIONAL_DETOUR)

입력 피처 CSV (preprocess_features.py 출력)
  필수: session_id, intent_label, <feature_spec.json의 features...>
  선택: player_id         플레이어 식별자 (없으면 session_id에서 추출)
        window_span_sec   --min-window-sec 필터에 사용

사용 예 (model_server 폴더에서)
  python training/preprocess_features.py --data-dir logs --out features/all.csv
  python training/train_rf.py --features features/all.csv
  python training/train_rf.py --features features/a.csv features/b.csv --no-grid --n-estimators 300 --max-depth 10
  python training/train_rf.py --features features/all.csv --dry-run      # 평가만, 저장하지 않음
"""

import argparse
import json
from pathlib import Path

import joblib
import numpy as np
import pandas as pd
import sklearn
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import classification_report, confusion_matrix, roc_auc_score
from sklearn.model_selection import GridSearchCV, GroupKFold

ROOT = Path(__file__).resolve().parent.parent
SPEC_PATH = ROOT / "feature_spec.json"

PARAM_GRID = {                      # 논문 5.4절과 같은 탐색 범위
    "n_estimators": [80, 100],
    "max_depth": [None, 10, 20],
    "min_samples_split": [2, 5],
}


def load_features(paths: list[Path], spec: dict, min_window_sec: float, group_by: str) -> pd.DataFrame:
    df = pd.concat([pd.read_csv(p) for p in paths], ignore_index=True)

    required = ["session_id", "intent_label", *spec["features"]]
    missing = [c for c in required if c not in df.columns]
    if missing:
        raise ValueError(f"피처 CSV에 필요한 컬럼이 없음 {missing} "
                         f"(preprocess_features.py 출력인지, 원본 CSV에 intent_label이 있었는지 확인)")

    n_total = len(df)
    df = df[df["intent_label"].isin(spec["labels"])]           # 라벨 없음·spec에 없는 라벨 제외
    n_unlabeled = n_total - len(df)
    if min_window_sec > 0 and "window_span_sec" in df.columns:
        df = df[df["window_span_sec"] >= min_window_sec]
    print(f"행 {n_total}개 → 학습 {len(df)}개 (라벨 제외 {n_unlabeled}개, "
          f"window 필터 제외 {n_total - n_unlabeled - len(df)}개)")

    df = df.copy()
    df[spec["features"]] = df[spec["features"]].fillna(0.0)    # 서버와 같이 결측값은 0.0
    sid = df["session_id"].astype(str)
    if group_by == "session":
        df["group"] = sid
    elif "player_id" in df.columns:
        df["group"] = df["player_id"].astype(str)
    else:
        df["group"] = sid.str.split("_").str[0]
    return df.reset_index(drop=True)


def balance_per_player(df: pd.DataFrame, seed: int) -> pd.DataFrame:
    """플레이어마다 다수 라벨을 소수 라벨 개수로 down-sampling (논문 5.3절). 라벨이 하나뿐이면 그대로 둔다."""
    parts = []
    for _, g in df.groupby("group", sort=False):
        counts = g["intent_label"].value_counts()
        if len(counts) < 2:
            parts.append(g)
            continue
        n = counts.min()
        parts += [s.sample(n=n, random_state=seed) for _, s in g.groupby("intent_label")]
    out = pd.concat(parts).sort_index()
    print(f"플레이어별 균형: {len(df)}개 → {len(out)}개")
    return out.reset_index(drop=True)


def build_model(args) -> RandomForestClassifier:
    return RandomForestClassifier(
        n_estimators=args.n_estimators,
        max_depth=args.max_depth,
        min_samples_leaf=args.min_samples_leaf,
        class_weight="balanced",          # 균형 처리 후에도 남는 불균형(라벨 1종 플레이어) 보정
        random_state=args.seed,
        n_jobs=-1,
    )


def fit_model(args, X, y, groups) -> tuple[RandomForestClassifier, dict | None]:
    """GridSearchCV(ROC AUC, 플레이어 단위 내부 CV)로 튜닝해 학습. 플레이어가 2명 미만이거나 --no-grid면 고정값."""
    n_groups = len(np.unique(groups))
    if args.no_grid or n_groups < 2:
        return build_model(args).fit(X, y), None
    base = RandomForestClassifier(class_weight="balanced", random_state=args.seed, n_jobs=-1)
    search = GridSearchCV(base, PARAM_GRID, scoring="roc_auc", cv=GroupKFold(n_splits=min(3, n_groups)))
    search.fit(X, y, groups=groups)
    return search.best_estimator_, search.best_params_


def evaluate(args, X, y, groups, labels: list[str]):
    """Leave-one-player-out. 같은 플레이어의 window는 서로 비슷하므로 행 단위로 나누면 성능이 부풀려진다."""
    pos = labels[1]
    eligible = [g for g in pd.unique(groups) if set(labels) <= set(y[groups == g])]
    if args.max_folds > 0:
        eligible = eligible[:args.max_folds]
    if not eligible or len(np.unique(groups)) < 2:
        print(f"두 라벨을 모두 가진 플레이어가 {len(eligible)}명, 전체 {len(np.unique(groups))}명이라 "
              f"교차검증을 건너뜀 (테스트 1명 + 학습 1명 이상 필요)")
        return

    print(f"\n[교차검증] Leave-one-player-out, fold {len(eligible)}개 (AUC 양성 = {pos})")
    aucs, y_all, pred_all = [], [], []
    for g in eligible:
        te = groups == g
        if len(np.unique(y[~te])) < 2:
            print(f"  {g:<10} 건너뜀 (학습 데이터 라벨이 1종)")
            continue
        model, params = fit_model(args, X[~te], y[~te], groups[~te])
        proba = model.predict_proba(X[te])[:, list(model.classes_).index(pos)]
        auc = roc_auc_score(y[te] == pos, proba)
        aucs.append(auc)
        y_all.append(y[te])
        pred_all.append(model.predict(X[te]))
        print(f"  {g:<10} n={te.sum():<5} AUC={auc:.3f}  {params or ''}")
    if not aucs:
        return

    print(f"평균 AUC {np.mean(aucs):.3f} ± {np.std(aucs):.3f} (fold {len(aucs)}개)")
    y_all, pred_all = np.concatenate(y_all), np.concatenate(pred_all)
    print(classification_report(y_all, pred_all, labels=labels, zero_division=0))
    print("혼동행렬 (행=정답, 열=예측)", labels)
    print(confusion_matrix(y_all, pred_all, labels=labels))


def main():
    ap = argparse.ArgumentParser(description="Intent RF 학습 (preprocess_features.py 출력 사용)")
    ap.add_argument("--features", type=Path, nargs="+", required=True, help="피처 CSV (여러 개 가능)")
    ap.add_argument("--out", type=Path, help="모델 저장 경로 (기본: models/<feature_spec.json의 model>)")
    ap.add_argument("--spec-out", type=Path, default=SPEC_PATH, help="feature_spec.json 저장 경로")
    ap.add_argument("--group-by", choices=["player", "session"], default="player",
                    help="교차검증·균형 처리 단위 (기본 player)")
    ap.add_argument("--no-balance", action="store_true", help="플레이어별 라벨 균형 처리를 하지 않음")
    ap.add_argument("--no-grid", action="store_true",
                    help="GridSearch 없이 --n-estimators/--max-depth/--min-samples-leaf 값으로 학습")
    ap.add_argument("--n-estimators", type=int, default=200)
    ap.add_argument("--max-depth", type=int, default=8)
    ap.add_argument("--min-samples-leaf", type=int, default=5)
    ap.add_argument("--min-window-sec", type=float, default=0.0,
                    help="이보다 짧은 window는 제외. 서버는 세션 시작 직후의 짧은 window로도 예측하므로 기본 0")
    ap.add_argument("--max-folds", type=int, default=0, help="테스트 플레이어 수 상한 (0 = 전체)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--dry-run", action="store_true", help="평가만 하고 모델·spec을 저장하지 않음")
    args = ap.parse_args()

    spec = json.loads(SPEC_PATH.read_text(encoding="utf-8"))
    names, labels = spec["features"], spec["labels"]

    df = load_features(args.features, spec, args.min_window_sec, args.group_by)
    if not args.no_balance:
        df = balance_per_player(df, args.seed)
    counts = df["intent_label"].value_counts()
    print("라벨 분포:", counts.to_dict(), f"/ {args.group_by} {df['group'].nunique()}개")
    if len(counts) < 2:
        raise ValueError(f"라벨이 2종류 이상 필요함 (현재 {counts.to_dict()})")

    X = df[names].to_numpy(dtype=float)                        # 반드시 spec 순서
    y = df["intent_label"].astype(str).to_numpy()
    groups = df["group"].to_numpy()

    evaluate(args, X, y, groups, labels)

    model, params = fit_model(args, X, y, groups)              # 최종 모델은 전체 데이터로 학습
    print(f"\n[최종 모델] {params if params else '고정 하이퍼파라미터 (--no-grid 또는 그룹 1개)'}")
    importances = sorted(zip(names, model.feature_importances_), key=lambda t: -t[1])
    print("[피처 중요도]")
    for name, imp in importances:
        print(f"  {name:<24} {imp:.3f}")

    if args.dry_run:
        print("\n--dry-run: 저장하지 않음")
        return

    out = args.out or ROOT / "models" / spec["model"]
    out.parent.mkdir(parents=True, exist_ok=True)
    joblib.dump(model, out)

    spec["version"] = spec.get("version", 0) + 1
    args.spec_out.parent.mkdir(parents=True, exist_ok=True)
    args.spec_out.write_text(json.dumps(spec, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print(f"\n모델 저장 → {out}  classes={list(model.classes_)}  scikit-learn {sklearn.__version__}")
    print(f"spec 저장 → {args.spec_out}  version={spec['version']}")


if __name__ == "__main__":
    main()

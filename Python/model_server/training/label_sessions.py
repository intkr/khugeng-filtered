#!/usr/bin/env python3
"""
세션 라벨 매핑 (오프라인, 초안) — 배회 세션 수집용

Unreal 텔레메트리 내보내기 CSV의 행마다 두 열로 intent_label을 정한다.
  self_reported_lost  Backspace ON 여부 (참가자 보고)
  scenario_condition  구간 조건 (directed / wayfinding / intentional_exploration)

라벨 규칙은 RULES 표 한 곳에만 있다.
  - scenario_condition이 있는 행: RULES 표를 따른다 (intentional_exploration 등).
  - scenario_condition이 없는 행: quest_events_*.csv의 free_roam_started ~ 다음 퀘스트 이벤트 사이
    (자유 탐색 구간)에 있으면 FREE_ROAM_RULES를 따른다.
    Backspace ON → EXPLORING, 누르지 않음 → COMMITTED (설계 의도).
  - 텔레메트리 파일은 Saved/Telemetry 아래 하위 폴더까지 모두 읽는다 (예: EXPLORING/).

  행 단위 라벨 → 피처 계산
    피처는 원본 timeline 전체로 계산한다 (라벨 없는 행을 미리 버리면 window가 끊긴다).
    라벨이 없는 행은 피처 CSV에서 intent_label이 빈 값이며, train_rf.py가 라벨 있는 행만 쓴다.

  LAG_MARGIN_SEC: Backspace 구간 시작 직후 이 시간 안의 행은 라벨을 비운다 (키 누름 지연 흡수).

출력
  features/labeled_features.csv     피처 CSV (intent_label 포함, 빈 값 = 제외)
  features/labeled_rows.csv        원본 행별 라벨과 규칙 이름 (검사·영상 대조용)
  features/labeled_canonical/*.csv  전처리 입력 형식 (검사용)

사용 예 (model_server 폴더에서)
  python training/label_sessions.py
  python training/label_sessions.py --lag-margin-sec 2
  python training/train_rf.py --features features/labeled_features.csv
"""

import argparse
import sys
from pathlib import Path

import numpy as np
import pandas as pd

MODEL_ROOT = Path(__file__).resolve().parent.parent            # Python/model_server
REPO_ROOT = Path(__file__).resolve().parents[3]                # khugeng
sys.path.insert(0, str(MODEL_ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import preprocess_features as pre                              # noqa: E402

DEFAULT_TELEMETRY_DIR = REPO_ROOT / "Saved" / "Telemetry"
COMMITTED = "COMMITTED"          # 목표 진행 (feature_spec.json labels)
EXPLORING = "EXPLORING"          # 배회 (feature_spec.json labels)
LOST = "LOST"                    # 길 잃음: 아직 feature_spec.json labels에 없음 → train_rf.py가 제외한다
LAG_MARGIN_SEC = 3.0

# (scenario_condition, self_reported_lost) -> (intent_label 또는 None, 규칙 이름)
# None = 라벨 없음 (제외). 길 잃음 라벨을 배회와 합칠지는 아직 정하지 않았다.
RULES = {
    ("intentional_exploration", True):  (EXPLORING, "exploration_reported"),
    ("intentional_exploration", False): (None,      "exploration_unreported"),
    ("wayfinding", True):               (LOST,      "wayfinding_reported"),
    ("wayfinding", False):              (None,      "wayfinding_unreported"),
    ("directed", False):                (COMMITTED, "directed_unreported"),
    ("directed", True):                 (None,      "directed_reported_review"),   # 지시에 없는 보고 → 검토 대상
}

# 시나리오 단계 밖의 자유 탐색 구간 (scenario_condition이 비어 있을 때만 적용)
# 누르지 않은 행은 COMMITTED로 간주한다 (의도된 설계: 보고하지 않은 시간 = 목표 진행)
FREE_ROAM_RULES = {
    True:  (EXPLORING, "free_roam_reported"),
    False: (COMMITTED, "free_roam_unreported"),
}
ROAM_START_EVENT = "free_roam_started"
# 자유 탐색을 끝내는 퀘스트 이벤트 (이 중 하나가 나오면 자유 탐색 구간이 끝난다)
ROAM_END_EVENTS = {"scenario_step_started", "quest_accepted", "quest_tracked",
                   "objective_activated", "dialogue_started"}


def free_roam_intervals(quest_path: Path) -> list[tuple[float, float]] | None:
    """quest_events CSV → 자유 탐색 구간 [(시작, 끝), ...] (session_elapsed_seconds 기준).
    파일이 없으면 None (이 경우 시나리오 없는 행은 라벨을 얻지 못한다)."""
    if not quest_path.exists():
        return None
    ev = pd.read_csv(quest_path).sort_values("session_elapsed_seconds")
    times = ev["session_elapsed_seconds"].to_numpy(float)
    names = ev["event"].astype(str).to_numpy()
    intervals = []
    for i, name in enumerate(names):
        if name != ROAM_START_EVENT:
            continue
        end = float("inf")
        for j in range(i + 1, len(names)):
            if names[j] in ROAM_END_EVENTS:
                end = times[j]
                break
        intervals.append((times[i], end))
    return intervals


def _col(df: pd.DataFrame, name: str, default) -> pd.Series:
    """열이 없는 구버전 CSV도 다룰 수 있도록 기본값 열을 만든다."""
    return df[name] if name in df.columns else pd.Series(default, index=df.index)


def assign_labels(raw: pd.DataFrame, lag_margin_sec: float = LAG_MARGIN_SEC,
                  roam: list[tuple[float, float]] | None = None,
                  lost_is_exploring: bool = False, simple: bool = False) -> pd.DataFrame:
    """내보내기 DataFrame 한 개 → intent_label, label_rule 열을 추가한 복사본.
    roam: free_roam_intervals()의 결과. None이면 퀘스트 이벤트를 찾지 못한 세션이다.
    lost_is_exploring: True면 Backspace로 보고된 행은 시나리오 조건과 관계없이 모두 EXPLORING이다
                       (lag 제외 구간 제외). False면 RULES / FREE_ROAM_RULES를 따른다."""
    df = raw.copy()
    t = df["session_elapsed_seconds"].to_numpy(float)
    cond = _col(df, "scenario_condition", "").fillna("").astype(str).str.strip()
    lost = _col(df, "self_reported_lost", False).astype(str).str.strip().str.lower().eq("true")
    seg = pd.to_numeric(_col(df, "lost_segment_id", 0), errors="coerce").fillna(0).astype(int)

    # Backspace 구간별 시작 시각 (그 구간에서 가장 이른 lost 행)
    in_seg = lost & (seg > 0)
    seg_start = pd.Series(t, index=df.index)[in_seg].groupby(seg[in_seg]).min()
    start = seg.map(seg_start).to_numpy(float)
    in_lag = lost.to_numpy() & (t - start < lag_margin_sec)     # start가 NaN이면 False

    in_roam = np.zeros(len(df), dtype=bool)
    for a, b in (roam or []):
        in_roam |= (t >= a) & (t < b)

    if simple:   # 단순 규칙: Backspace 보고 = EXPLORING, 나머지 모든 행 = COMMITTED (조건·lag·구간 무시)
        df["intent_label"] = np.where(lost, EXPLORING, COMMITTED)
        df["label_rule"] = np.where(lost, "backspace_exploring", "rest_committed")
        return df

    labels, rules = [], []
    for c, l, lag, r in zip(cond, lost, in_lag, in_roam):
        if lost_is_exploring and l:
            label, rule = EXPLORING, "lost_reported"
        elif c:
            label, rule = RULES.get((c, bool(l)), (None, "unmapped_condition"))
        elif roam is None:
            label, rule = None, "no_quest_events"
        elif r:
            label, rule = FREE_ROAM_RULES[bool(l)]
        else:
            label, rule = None, ("lost_no_condition" if l else "no_condition")
        if lag:
            label, rule = None, "lag_margin"
        labels.append(label or "")
        rules.append(rule)

    df["intent_label"] = labels
    df["label_rule"] = rules
    return df


def to_labeled_canonical(labeled: pd.DataFrame, out_path: Path) -> Path:
    """라벨을 붙인 내보내기 DataFrame → preprocess 입력 형식 CSV.
    _from_telemetry_export는 intent_label을 버리므로 변환 후에 다시 붙인다."""
    canon = pre._from_telemetry_export(labeled)
    canon["intent_label"] = labeled["intent_label"].to_numpy()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    canon.to_csv(out_path, index=False)
    return out_path


def main():
    ap = argparse.ArgumentParser(description="세션 행 라벨 매핑 → 피처 CSV")
    ap.add_argument("--telemetry-dir", type=Path, default=DEFAULT_TELEMETRY_DIR)
    ap.add_argument("--out", type=Path, default=MODEL_ROOT / "features" / "labeled_features.csv")
    ap.add_argument("--lag-margin-sec", type=float, default=LAG_MARGIN_SEC)
    ap.add_argument("--lost-is-exploring", action="store_true",
                    help="Backspace 보고 행을 시나리오 조건과 관계없이 모두 EXPLORING으로 본다")
    ap.add_argument("--simple-labels", action="store_true",
                    help="Backspace 보고 = EXPLORING, 나머지 모든 행 = COMMITTED (단순 규칙)")
    args = ap.parse_args()

    # 하위 폴더(예: EXPLORING/)까지 찾는다. lost 구간 파일은 제외한다 (메인 CSV에 같은 행이 있다).
    files = sorted(p for p in args.telemetry_dir.rglob("telemetry_*.csv") if not p.stem.endswith("_lost"))
    if not files:
        sys.exit(f"telemetry_*.csv 파일이 없습니다: {args.telemetry_dir}")

    feat_frames, audit_frames = [], []
    canon_dir = args.out.parent / "labeled_canonical"
    for path in files:
        suffix = path.stem[len("telemetry_"):]
        roam = free_roam_intervals(path.parent / f"quest_events_{suffix}.csv")
        labeled = assign_labels(pd.read_csv(path), args.lag_margin_sec, roam,
                                args.lost_is_exploring, args.simple_labels)
        canon = to_labeled_canonical(labeled, canon_dir / f"{path.stem}.csv")
        feats = pre.process_session(canon, path.stem)
        feats["player_id"] = path.stem
        feat_frames.append(feats)
        rel = str(path.relative_to(args.telemetry_dir))
        audit_frames.append(labeled.assign(source_file=rel))

        counts = labeled["label_rule"].value_counts().to_dict()
        roam_txt = f"자유 탐색 구간 {len(roam)}개" if roam is not None else "quest_events 없음"
        print(f"{rel}: 행 {len(labeled)}개, {roam_txt} → {counts}")

    feats_all = pd.concat(feat_frames, ignore_index=True)
    audit_all = pd.concat(audit_frames, ignore_index=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    feats_all.to_csv(args.out, index=False)
    audit_path = args.out.with_name("labeled_rows.csv")
    audit_all.to_csv(audit_path, index=False)

    labeled_windows = feats_all["intent_label"].dropna()
    print(f"\n피처 CSV: {args.out}  (window {len(feats_all)}개, 라벨 있음 {len(labeled_windows)}개)")
    print(f"행 감사 CSV: {audit_path}")
    print("window 라벨 분포:", labeled_windows.value_counts().to_dict() or "없음")
    if labeled_windows.empty:
        print("경고: 라벨이 붙은 행이 없습니다. scenario_condition과 self_reported_lost 열이 "
              "있는 신규 빌드 CSV인지, 배회 세션에서 Backspace를 눌렀는지 확인하세요.")


if __name__ == "__main__":
    main()

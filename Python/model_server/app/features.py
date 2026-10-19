# window → 피처 계산 (B·C 공용, 서버 실시간 / 오프라인 학습 공통 로직)
# 피처 계산 로직은 이 파일에만 둔다. training/preprocess_features.py도 이 함수를 호출한다.
#
# 입력 window: 시간순 TelemetryFrame 목록 (feature_spec.json의 sample_rate_hz 주기)
# 단위: 거리 cm, 속도 cm/s, 각도 deg, 시간 s (Telemetry와 동일)

from pathlib import Path
import json, math

from .schemas import TelemetryFrame

ROOT = Path(__file__).resolve().parent.parent
SPEC = json.loads((ROOT / "feature_spec.json").read_text(encoding="utf-8"))

FEATURE_NAMES: list[str] = SPEC["features"]
WINDOW_SEC: float = SPEC["window_sec"]
SAMPLE_RATE_HZ: float = SPEC["sample_rate_hz"]

# 피처 계산 상수 (파일럿 테스트 후 조정할 초안 수치)
STOP_SPEED_CM_S = 10.0       # 수평 속도가 이보다 작으면 정지
PROGRESS_EPS_CM = 25.0       # tick 간 Goal 거리 변화가 이보다 작으면 오차로 보고 무시


def _wrap_deg(a: float) -> float:
    """각도를 [-180, 180) 범위로 감싼다."""
    return (a + 180.0) % 360.0 - 180.0


def _hspeed(f: TelemetryFrame) -> float:
    return math.hypot(f.velocity_cm_s.x, f.velocity_cm_s.y)


def _goal_dist(f: TelemetryFrame, goal_id: str) -> float | None:
    """경로 거리. 값이 없거나 음수(경로 탐색 실패)면 None."""
    d = f.poi_nav_distance_cm.get(goal_id)
    return d if d is not None and d >= 0 else None


def recent(window: list[TelemetryFrame], window_sec: float = WINDOW_SEC) -> list[TelemetryFrame]:
    """마지막 frame 기준 window_sec 이내의 frame만 남긴다."""
    if not window:
        return []
    t_end = window[-1].timestamp
    return [f for f in window if t_end - f.timestamp <= window_sec + 1e-9]


def candidate_goal(window: list[TelemetryFrame]) -> str | None:
    """경로 거리가 가장 꾸준히 감소하는 POI. 감소한 tick 수 → 순감소량 순으로 비교."""
    best, best_key = None, (0, 0.0)
    pois = set().union(*(f.poi_nav_distance_cm for f in window)) if window else set()
    for poi in sorted(pois):
        ds = [d for f in window if (d := _goal_dist(f, poi)) is not None]
        if len(ds) < 2:
            continue
        drops = sum(1 for a, b in zip(ds, ds[1:]) if a - b > PROGRESS_EPS_CM)
        key = (drops, ds[0] - ds[-1])
        if key > best_key:
            best, best_key = poi, key
    return best


def compute_features(window: list[TelemetryFrame], goal_id: str | None) -> dict[str, float]:
    """window 하나 → feature_spec.json의 features 순서를 따르는 피처 dict.

    goal_id가 None이면(EXPLORING) candidate_goal()로 고른 POI를 기준으로 계산한다.
    데이터가 부족한 항목은 0.0으로 채운다 (RF 입력에 NaN을 넣지 않기 위함).
    """
    w = recent(window)
    if not w:
        return dict.fromkeys(FEATURE_NAMES, 0.0)

    t = [f.timestamp for f in w]
    span = t[-1] - t[0]
    goal = goal_id if goal_id is not None else candidate_goal(w)

    # Goal 거리 기반: progress_rate, no_progress_sec, backtrack_ratio
    pts = [(f.timestamp, d, f) for f in w if goal and (d := _goal_dist(f, goal)) is not None]
    progress_rate, no_progress_sec, backtrack_ratio = 0.0, span, 0.0
    if len(pts) >= 2:
        (t0, d0, _), (t1, d1, _) = pts[0], pts[-1]
        if t1 > t0:
            progress_rate = (d0 - d1) / (t1 - t0)          # 양수 = Goal에 가까워짐

        best, t_best = d0, t0                               # 최단 거리를 마지막으로 갱신한 시점
        for ti, d, _ in pts[1:]:
            if d < best - PROGRESS_EPS_CM:
                best, t_best = d, ti
        no_progress_sec = t[-1] - t_best

        moving = [(a, b) for a, b in zip(pts, pts[1:]) if _hspeed(b[2]) >= STOP_SPEED_CM_S]
        if moving:
            back = sum(1 for a, b in moving if b[1] - a[1] > PROGRESS_EPS_CM)
            backtrack_ratio = back / len(moving)

    # Region 재방문: 떠났던 region에 다시 들어간 횟수
    revisit_count, seen = 0, {w[0].region_id}
    for a, b in zip(w, w[1:]):
        if b.region_id != a.region_id:
            if b.region_id in seen:
                revisit_count += 1
            seen.add(b.region_id)

    stop_ratio = sum(1 for f in w if _hspeed(f) < STOP_SPEED_CM_S) / len(w)
    yaw_scan_deg = sum(abs(_wrap_deg(b.camera_yaw - a.camera_yaw)) for a, b in zip(w, w[1:]))

    feats = {
        "progress_rate": progress_rate,
        "no_progress_sec": no_progress_sec,
        "revisit_count": float(revisit_count),
        "backtrack_ratio": backtrack_ratio,
        "stop_ratio": stop_ratio,
        "yaw_scan_deg": yaw_scan_deg,
    }
    return {name: feats[name] for name in FEATURE_NAMES}   # spec에 없는 이름이면 KeyError

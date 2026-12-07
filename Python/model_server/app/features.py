# window → 피처 계산 (B·C 공용, 서버 실시간 / 오프라인 학습 공통 로직)
# 피처 계산 로직은 이 파일에만 둔다. training/preprocess_features.py도 이 함수를 호출한다.
#
# 입력 window: 시간순 TelemetryFrame 목록 (feature_spec.json의 sample_rate_hz 주기)
# 단위: 거리 cm, 속도 cm/s, 각도 deg, 시간 s (Telemetry와 동일)
#
# 피처 구성은 Signals of Struggle (Ali & Thue, AIIDE 2025)을 참고했다.
#   - Time Elapsed / Progression 엔지니어링 피처 → goal_elapsed_sec, goal_progress_ratio (GoalContext)
#   - window 크기에 따라 성능이 달라짐 → 일부 피처를 window_sec(20s)와 short_window_sec(5s)로 함께 계산

from pathlib import Path
import json, math, statistics

from .schemas import TelemetryFrame

ROOT = Path(__file__).resolve().parent.parent
SPEC = json.loads((ROOT / "feature_spec.json").read_text(encoding="utf-8"))

FEATURE_NAMES: list[str] = SPEC["features"]
WINDOW_SEC: float = SPEC["window_sec"]
SHORT_WINDOW_SEC: float = SPEC["short_window_sec"]
SAMPLE_RATE_HZ: float = SPEC["sample_rate_hz"]

# 피처 계산 상수 (파일럿 테스트 후 조정할 초안 수치)
STOP_SPEED_CM_S = 10.0       # 수평 속도가 이보다 작으면 정지
PROGRESS_EPS_CM = 25.0       # tick 간 Goal 거리 변화가 이보다 작으면 오차로 보고 무시
YAW_EPS_DEG = 5.0            # tick 간 yaw 변화가 이보다 작으면 회전 방향 전환으로 세지 않음


def _wrap_deg(a: float) -> float:
    """각도를 [-180, 180) 범위로 감싼다."""
    return (a + 180.0) % 360.0 - 180.0


def _hspeed(f: TelemetryFrame) -> float:
    return math.hypot(f.velocity_cm_s.x, f.velocity_cm_s.y)


def _goal_dist(f: TelemetryFrame, goal_id: str) -> float | None:
    """경로 거리. 값이 없거나 음수(경로 탐색 실패)면 None."""
    d = f.poi_nav_distance_cm.get(goal_id)
    return d if d is not None and d >= 0 else None


def nearest_poi_nav_distance(f: TelemetryFrame) -> float | None:
    """프레임에 들어온 POI 중 현재 플레이어와 가장 가까운 경로 거리(cm). 음수(탐색 실패)를 뺀 뒤 최솟값. 없으면 None.
    Goal POI도 포함한다 (Goal 거리만 필요하면 _goal_dist 사용)."""
    ds = [d for d in f.poi_nav_distance_cm.values() if d is not None and d >= 0]
    return min(ds) if ds else None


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


class GoalContext:
    """Goal을 정한 시점의 timestamp와 Goal 거리. window_sec보다 오래 유지돼야 하므로 window 밖에 둔다.

    서버(Session)와 오프라인(preprocess_features)이 같은 순서로 reset()/update()를 호출한다.
    """

    def __init__(self):
        self.reset()

    def reset(self):
        self.goal_id: str | None = None
        self.start_ts: float | None = None
        self.start_dist: float | None = None

    def update(self, frame: TelemetryFrame, goal_id: str | None):
        if self.start_ts is None or goal_id != self.goal_id:
            self.goal_id, self.start_ts, self.start_dist = goal_id, frame.timestamp, None
        if self.start_dist is None and goal_id is not None:
            self.start_dist = _goal_dist(frame, goal_id)    # 거리가 처음 잡힌 frame 기준


def _progress_rate(w: list[TelemetryFrame], poi: str) -> float:
    """(첫 거리 − 마지막 거리) / 경과 시간 (cm/s). 양수 = POI에 가까워짐."""
    pts = [(f.timestamp, d) for f in w if (d := _goal_dist(f, poi)) is not None]
    if len(pts) < 2 or pts[-1][0] <= pts[0][0]:
        return 0.0
    (t0, d0), (t1, d1) = pts[0], pts[-1]
    return (d0 - d1) / (t1 - t0)


def _yaw_deltas(w: list[TelemetryFrame]) -> list[float]:
    return [_wrap_deg(b.camera_yaw - a.camera_yaw) for a, b in zip(w, w[1:])]


def compute_features(window: list[TelemetryFrame], goal_id: str | None,
                     ctx: GoalContext | None = None) -> dict[str, float]:
    """window 하나 → feature_spec.json의 features 순서를 따르는 피처 dict.

    goal_id가 None이면(EXPLORING) candidate_goal()로 고른 POI를 기준으로 계산한다.
    ctx가 없거나 기준 Goal과 다르면 Goal 시작 시점은 window 안에서 Goal 거리가 있는 첫 frame으로 본다.
    데이터가 부족한 항목은 0.0으로 채운다 (RF 입력에 NaN을 넣지 않기 위함).
    """
    w = recent(window)
    if not w:
        return dict.fromkeys(FEATURE_NAMES, 0.0)
    w_short = recent(w, SHORT_WINDOW_SEC)

    t = [f.timestamp for f in w]
    span = t[-1] - t[0]
    goal = goal_id if goal_id is not None else candidate_goal(w)

    # Goal 거리 기반: progress_rate(_short), no_progress_sec, backtrack_ratio
    pts = [(f.timestamp, d, f) for f in w if goal and (d := _goal_dist(f, goal)) is not None]
    progress_rate = _progress_rate(w, goal) if goal else 0.0
    progress_rate_short = _progress_rate(w_short, goal) if goal else 0.0
    no_progress_sec, backtrack_ratio = span, 0.0
    if len(pts) >= 2:
        best, t_best = pts[0][1], pts[0][0]                 # 최단 거리를 마지막으로 갱신한 시점
        for ti, d, _ in pts[1:]:
            if d < best - PROGRESS_EPS_CM:
                best, t_best = d, ti
        no_progress_sec = t[-1] - t_best

        moving = [(a, b) for a, b in zip(pts, pts[1:]) if _hspeed(b[2]) >= STOP_SPEED_CM_S]
        if moving:
            back = sum(1 for a, b in moving if b[1] - a[1] > PROGRESS_EPS_CM)
            backtrack_ratio = back / len(moving)

    # Goal 시작 시점 기준: goal_elapsed_sec, goal_progress_ratio (논문의 Time Elapsed / Progression)
    if ctx is not None and ctx.start_ts is not None and ctx.goal_id == goal:
        start_ts, start_dist = ctx.start_ts, ctx.start_dist
    elif pts:
        start_ts, start_dist = pts[0][0], pts[0][1]
    else:
        start_ts, start_dist = t[0], None
    goal_elapsed_sec = t[-1] - start_ts
    goal_progress_ratio = 0.0
    if pts and start_dist is not None and start_dist > 0:
        goal_progress_ratio = min(1.0, max(-1.0, 1.0 - pts[-1][1] / start_dist))

    # 이동 패턴
    hs = [_hspeed(f) for f in w]
    speed_mean = sum(hs) / len(hs)
    speed_cv = statistics.pstdev(hs) / speed_mean if speed_mean >= STOP_SPEED_CM_S else 0.0
    stop_ratio = sum(1 for s in hs if s < STOP_SPEED_CM_S) / len(w)

    path_len = sum(math.hypot(b.position.x - a.position.x, b.position.y - a.position.y)
                   for a, b in zip(w, w[1:]))
    net = math.hypot(w[-1].position.x - w[0].position.x, w[-1].position.y - w[0].position.y)
    path_straightness = net / path_len if path_len >= PROGRESS_EPS_CM else 0.0

    headings = [math.degrees(math.atan2(f.velocity_cm_s.y, f.velocity_cm_s.x))
                for f, s in zip(w, hs) if s >= STOP_SPEED_CM_S]
    heading_change_deg = sum(abs(_wrap_deg(b - a)) for a, b in zip(headings, headings[1:]))

    # 시선
    yaw_scan_deg = sum(abs(d) for d in _yaw_deltas(w))
    yaw_scan_short = sum(abs(d) for d in _yaw_deltas(w_short))
    turns = [d for d in _yaw_deltas(w) if abs(d) > YAW_EPS_DEG]
    yaw_reversal_count = sum(1 for a, b in zip(turns, turns[1:]) if (a > 0) != (b > 0))

    # Region: 바뀐 횟수, 떠났던 region에 다시 들어간 횟수
    revisit_count, region_change_count, seen = 0, 0, {w[0].region_id}
    for a, b in zip(w, w[1:]):
        if b.region_id != a.region_id:
            region_change_count += 1
            if b.region_id in seen:
                revisit_count += 1
            seen.add(b.region_id)

    # Goal 외 POI 중 가장 빠르게 가까워지는 POI (의도적 우회 신호)
    others = set().union(*(f.poi_nav_distance_cm for f in w)) - {goal}
    other_poi_approach_rate = max((_progress_rate(w, p) for p in others), default=0.0)

    feats = {
        "progress_rate": progress_rate,
        "progress_rate_short": progress_rate_short,
        "no_progress_sec": no_progress_sec,
        "backtrack_ratio": backtrack_ratio,
        "goal_progress_ratio": goal_progress_ratio,
        "goal_elapsed_sec": goal_elapsed_sec,
        "speed_mean": speed_mean,
        "speed_cv": speed_cv,
        "stop_ratio": stop_ratio,
        "path_straightness": path_straightness,
        "heading_change_deg": heading_change_deg,
        "yaw_scan_deg": yaw_scan_deg,
        "yaw_scan_short": yaw_scan_short,
        "yaw_reversal_count": float(yaw_reversal_count),
        "revisit_count": float(revisit_count),
        "region_change_count": float(region_change_count),
        "other_poi_approach_rate": other_poi_approach_rate,
    }
    return {name: feats[name] for name in FEATURE_NAMES}   # spec에 없는 이름이면 KeyError

# tests/test_features.py
# app/features.py 단위 테스트. 손으로 만든 window로 각 피처의 정의를 확인한다.
import pytest

from app import features
from app.features import GoalContext, compute_features
from app.schemas import TelemetryFrame


def fr(t, x=0.0, y=0.0, vx=0.0, vy=0.0, yaw=0.0, region="A", pois=None):
    return TelemetryFrame(
        session_id="T", sequence=int(t), timestamp=float(t),
        position={"x": x, "y": y, "z": 0.0}, velocity_cm_s={"x": vx, "y": vy, "z": 0.0},
        camera_yaw=yaw, camera_pitch=0.0, region_id=region,
        poi_nav_distance_cm=pois if pois is not None else {})


def straight(n=10, speed=100.0):
    """Tower 쪽으로 x축을 따라 초당 speed cm 직진, Ruins 거리는 고정"""
    return [fr(t, x=speed * t, vx=speed,
               pois={"Tower": 2000.0 - speed * t, "Ruins": 3000.0}) for t in range(n)]


def test_keys_follow_spec():
    assert list(compute_features(straight(), "Tower")) == features.FEATURE_NAMES
    assert compute_features([], "Tower") == dict.fromkeys(features.FEATURE_NAMES, 0.0)


def test_straight_movement():
    f = compute_features(straight(), "Tower")
    assert f["progress_rate"] == pytest.approx(100.0)
    assert f["progress_rate_short"] == pytest.approx(100.0)
    assert f["path_straightness"] == pytest.approx(1.0)
    assert f["heading_change_deg"] == 0.0
    assert f["speed_mean"] == pytest.approx(100.0)
    assert f["speed_cv"] == pytest.approx(0.0)
    assert f["stop_ratio"] == 0.0
    assert f["other_poi_approach_rate"] == 0.0           # Ruins는 거리 변화 없음


def test_short_window_differs_from_long():
    """앞 10초는 Goal 쪽, 뒤 5초는 반대로 이동 → 5초 window만 음수"""
    w = [fr(t, x=100.0 * t, vx=100.0, pois={"Tower": 2000.0 - 100.0 * t}) for t in range(11)]
    w += [fr(t, x=1000.0 - 100.0 * (t - 10), vx=-100.0, pois={"Tower": 1000.0 + 100.0 * (t - 10)})
          for t in range(11, 16)]
    f = compute_features(w, "Tower")
    assert f["progress_rate_short"] == pytest.approx(-100.0)
    assert f["progress_rate"] > f["progress_rate_short"]


def test_back_and_forth_is_not_straight():
    xs = [0, 100, 200, 100, 0, 100, 200, 100, 0]
    w = [fr(t, x=x, vx=100.0 if i % 4 < 2 else -100.0) for i, (t, x) in enumerate(zip(range(9), xs))]
    f = compute_features(w, None)
    assert f["path_straightness"] == pytest.approx(0.0)
    assert f["heading_change_deg"] > 0.0


def test_yaw_reversals_and_short_scan():
    yaws = [0, 30, 0, 30, 0, 30]                         # 좌우 왕복 → 방향 전환 4회
    w = [fr(t, yaw=y) for t, y in enumerate(yaws)]
    f = compute_features(w, None)
    assert f["yaw_reversal_count"] == 4.0
    assert f["yaw_scan_deg"] == pytest.approx(150.0)
    assert f["yaw_scan_short"] == pytest.approx(150.0)   # 5초 안에 모두 들어옴

    tiny = [fr(t, yaw=(t % 2) * 2.0) for t in range(6)]  # YAW_EPS_DEG 미만 흔들림은 무시
    assert compute_features(tiny, None)["yaw_reversal_count"] == 0.0


def test_regions():
    w = [fr(t, region=r) for t, r in enumerate("AABBA")]
    f = compute_features(w, None)
    assert f["region_change_count"] == 2.0
    assert f["revisit_count"] == 1.0


def test_other_poi_approach():
    w = [fr(t, x=100.0 * t, vx=100.0, pois={"Tower": 2000.0, "Ruins": 3000.0 - 150.0 * t})
         for t in range(6)]
    f = compute_features(w, "Tower")
    assert f["other_poi_approach_rate"] == pytest.approx(150.0)
    assert f["progress_rate"] == 0.0


def test_goal_context_outlives_window():
    """window(20s)보다 오래 같은 Goal을 따라가면 ctx 기준으로 경과 시간·진행률을 계산"""
    w, ctx = straight(n=31, speed=50.0), GoalContext()   # 0~30초, 2000cm → 500cm
    for f in w:
        ctx.update(f, "Tower")
    with_ctx = compute_features(w, "Tower", ctx)
    assert with_ctx["goal_elapsed_sec"] == pytest.approx(30.0)
    assert with_ctx["goal_progress_ratio"] == pytest.approx(1 - 500.0 / 2000.0)

    no_ctx = compute_features(w, "Tower")                # window 첫 frame(10초, 1500cm) 기준
    assert no_ctx["goal_elapsed_sec"] == pytest.approx(20.0)
    assert no_ctx["goal_progress_ratio"] == pytest.approx(1 - 500.0 / 1500.0)


def test_goal_context_resets_on_goal_change():
    ctx, w = GoalContext(), straight(n=5)
    for f in w:
        ctx.update(f, "Tower")
    ctx.update(w[-1], "Ruins")
    assert (ctx.goal_id, ctx.start_ts, ctx.start_dist) == ("Ruins", 4.0, 3000.0)
    # 기준 Goal과 다른 ctx는 무시하고 window 기준으로 계산
    assert compute_features(w, "Tower", ctx)["goal_elapsed_sec"] == pytest.approx(4.0)


def test_goal_progress_ratio_clipped():
    w = [fr(t, pois={"Tower": 100.0 + 1000.0 * t}) for t in range(3)]   # 100 → 2100cm
    assert compute_features(w, "Tower")["goal_progress_ratio"] == -1.0

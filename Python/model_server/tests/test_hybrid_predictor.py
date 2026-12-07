# tests/test_hybrid_predictor.py
# Hybrid Intent 예측기. RF는 고정 응답을 주는 가짜 객체로 대체하고, 합성 피처 dict만 쓴다.
import pytest

from app import features
from app.hybrid_predictor import HybridPredictor, validate_hybrid_config
from app.rule_predictor import RuleConfigError, load_rule_config, DEFAULT_CONFIG

CM, EX = "COMMITTED", "EXPLORING"
OK = {}                                                  # 차단 조건이 하나도 없는 배회 프레임 (모든 피처 0)
NEAR, FAR = 100.0, 900.0                                 # 가장 가까운 POI 경로거리 (near_goal_cm 기준 300)

# 차단 조건 각각의 "걸리는" 값 (임계값 바로 위/아래는 아래 boundary 테스트에서 확인)
BLOCKS = [
    dict(progress_rate_short=-0.1),
    dict(yaw_reversal_count=4.0),
    dict(stop_ratio=0.31),
    dict(no_progress_sec=10.0),
    dict(heading_change_deg=360.0),
]


def feats(**over):
    f = dict.fromkeys(features.FEATURE_NAMES, 0.0)
    f.update(over)
    return f


class FakeRF:
    """predict할 때마다 미리 정한 라벨을 순서대로 낸다 (마지막 라벨 반복)."""
    def __init__(self, *labels):
        self.labels = list(labels)
        self.i = 0

    def predict(self, features, now=None, goal_distance_cm=None):
        lab = self.labels[min(self.i, len(self.labels) - 1)]
        self.i += 1
        return lab


def make(rf, **hybrid_over):
    cfg = load_rule_config(DEFAULT_CONFIG)
    cfg = {"explore": dict(cfg["explore"]), "progress": dict(cfg["progress"]),
           "hybrid": dict(cfg["hybrid"], **hybrid_over)}
    return HybridPredictor(rf, config=cfg)


def run(p, f, t, nearest=FAR):
    return p.predict(f, now=t, nearest_poi_nav_distance_cm=nearest)


# 1. 차단 조건이 없으면 RF EXPLORING이 enter 디바운스(3틱) 후 EXPLORING
def test_exploring_passes_when_no_block():
    p = make(FakeRF(EX))
    assert [run(p, feats(**OK), t) for t in (0, 1, 2)] == [CM, CM, EX]


# 2. RF가 COMMITTED면 COMMITTED (배회 중이면 exit 디바운스 2틱 뒤 해제)
def test_rf_committed_follows_rf_with_exit_debounce():
    p = make(FakeRF(EX, EX, EX, CM, CM))
    out = [run(p, feats(**OK), t) for t in range(5)]
    assert out == [CM, CM, EX, EX, CM]


# 3. 차단 조건 하나라도 걸리면 즉시 COMMITTED (디바운스 없음), 근방이 아닐 때
@pytest.mark.parametrize("bad", BLOCKS)
def test_each_block_condition_is_immediate_when_far(bad):
    p = make(FakeRF(EX))
    p.exploring = True
    assert run(p, feats(**bad), 0, FAR) == CM
    assert p.exploring is False


# 3-1. 임계값 경계: 같은 조건이라도 임계값 안쪽이면 차단되지 않는다
@pytest.mark.parametrize("ok_val", [
    dict(progress_rate_short=0.0),
    dict(yaw_reversal_count=3.0),
    dict(stop_ratio=0.3),                                # stop_ratio는 초과일 때만 차단
    dict(no_progress_sec=9.9),
    dict(heading_change_deg=359.9),
])
def test_values_inside_thresholds_do_not_block(ok_val):
    p = make(FakeRF(EX))
    assert [run(p, feats(**ok_val), t, FAR) for t in (0, 1, 2)] == [CM, CM, EX]


# 4. 근방 예외: 가장 가까운 POI가 near_goal_cm 이하이면 모든 차단 조건을 무시한다
@pytest.mark.parametrize("bad", BLOCKS)
def test_near_goal_exempts_all_block_conditions(bad):
    p = make(FakeRF(EX))
    assert [run(p, feats(**bad), t, NEAR) for t in (0, 1, 2)] == [CM, CM, EX]


def test_near_boundary_is_inclusive():
    f = feats(yaw_reversal_count=5.0)
    p = make(FakeRF(EX))
    assert [run(p, f, t, 300.0) for t in (0, 1, 2)] == [CM, CM, EX]   # 300 이하 → 근방
    p2 = make(FakeRF(EX))
    assert run(p2, f, 0, 300.1) == CM                                 # 초과 → 차단


def test_no_nearest_distance_means_not_near():
    p = make(FakeRF(EX))
    assert run(p, feats(yaw_reversal_count=5.0), 0, None) == CM


# 5. 제거된 조건(백트래킹, 재방문, POI 접근 타임아웃)은 더 이상 차단하지 않는다
def test_removed_conditions_do_not_block():
    p = make(FakeRF(EX))
    f = feats(backtrack_ratio=0.9, revisit_count=5.0, other_poi_approach_rate=0.0)
    assert [run(p, f, t, FAR) for t in (0, 1, 2)] == [CM, CM, EX]


# 6. 차단 프레임은 enter 디바운스 카운터를 0으로 되돌린다
def test_block_resets_enter_debounce():
    p = make(FakeRF(EX))
    ok, bad = feats(), feats(stop_ratio=0.5)
    seq = [ok, ok, bad, ok, ok, ok]
    assert [run(p, f, t, FAR) for t, f in enumerate(seq)] == [CM, CM, CM, CM, CM, EX]


# 7. 설정 임계값을 바꾸면 판정도 바뀐다
def test_config_threshold_is_used():
    p = make(FakeRF(EX), no_progress_max_sec=5.0)
    assert run(p, feats(no_progress_sec=5.0), 0, FAR) == CM
    p2 = make(FakeRF(EX), no_progress_max_sec=5.0)
    assert [run(p2, feats(no_progress_sec=4.9), t, FAR) for t in (0, 1, 2)] == [CM, CM, EX]


# 8. for_session은 RF·설정은 공유하고 상태는 분리
def test_for_session_gets_fresh_state_but_shares_rf():
    rf = FakeRF(EX)
    base = make(rf)
    s1, s2 = base.for_session(), base.for_session()
    assert s1.rf is rf and s2.rf is rf
    for t in range(3):
        run(s1, feats(**OK), t)
    assert s1.exploring is True and s2.exploring is False


# 9. reset은 배회 상태와 디바운스 카운터를 비운다
def test_reset_clears_state():
    p = make(FakeRF(EX))
    for t in range(3):
        run(p, feats(**OK), t)
    assert p.exploring is True
    p.reset()
    assert p.exploring is False and p.enter_ticks == 0 and p.exit_ticks == 0


# 10. 설정 검증
def test_hybrid_section_is_validated():
    cfg = load_rule_config(DEFAULT_CONFIG)
    with pytest.raises(RuleConfigError, match="hybrid"):
        validate_hybrid_config({"explore": {}, "progress": {}}, "x")
    with pytest.raises(RuleConfigError, match="near_goal_cm"):
        validate_hybrid_config(dict(cfg, hybrid={"near_goal_cm": -1, "no_progress_max_sec": 10, "heading_change_max_deg": 360}), "x")
    with pytest.raises(RuleConfigError, match="no_progress_max_sec"):
        validate_hybrid_config(dict(cfg, hybrid={"near_goal_cm": 300, "no_progress_max_sec": 0, "heading_change_max_deg": 360}), "x")
    with pytest.raises(RuleConfigError, match="heading_change_max_deg"):
        validate_hybrid_config(dict(cfg, hybrid={"near_goal_cm": 300, "no_progress_max_sec": 10, "heading_change_max_deg": 0}), "x")
    with pytest.raises(RuleConfigError, match="no_progress_max_sec"):
        validate_hybrid_config(dict(cfg, hybrid={"near_goal_cm": 300, "heading_change_max_deg": 360}), "x")

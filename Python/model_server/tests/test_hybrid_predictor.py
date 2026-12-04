# tests/test_hybrid_predictor.py
# Hybrid Intent 예측기. RF는 고정 응답을 주는 가짜 객체로 대체하고, 합성 피처 dict만 쓴다.
import pytest

from app import features
from app.hybrid_predictor import HybridPredictor, validate_hybrid_config
from app.rule_predictor import RuleConfigError, load_rule_config, DEFAULT_CONFIG

CM, EX = "COMMITTED", "EXPLORING"
APPROACH = dict(other_poi_approach_rate=80.0)            # 다른 POI에 접근 중 (기준 50 cm/s 초과)
NO_APPROACH = dict(other_poi_approach_rate=0.0)
OK = dict(APPROACH, progress_rate_short=0.3)             # 차단 조건 없는 배회 프레임 (progress_rate_short ≥ 0)
NEAR, FAR = 100.0, 900.0                                  # 목표 경로거리 (near_goal_cm 기준 300)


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


def run(p, f, t, dist=FAR):
    return p.predict(f, now=t, goal_distance_cm=dist)


def warm(p):
    """POI 접근 기록(t=0)만 만든다. predict를 부르면 RF 호출과 디바운스 tick이 같이 쌓이므로 직접 설정한다."""
    p.last_poi_ts = 0.0


# 1. 기본 배회 판정: 접근이 있고 차단 조건이 없으면 RF EXPLORING이 디바운스 후 EXPLORING
def test_exploring_passes_when_no_block_and_poi_approach():
    p = make(FakeRF(EX))
    assert [run(p, feats(**OK), t) for t in (0, 1, 2)] == [CM, CM, EX]   # enter_consecutive_ticks = 3


# 2. RF가 COMMITTED면 COMMITTED (배회 중이면 exit 디바운스 2틱 뒤 해제)
def test_rf_committed_follows_rf_with_exit_debounce():
    p = make(FakeRF(EX, EX, EX, CM, CM))
    out = [run(p, feats(**OK), t) for t in range(5)]
    assert out == [CM, CM, EX, EX, CM]


# 3. 절대 차단: 목표 근방이어도 즉시 COMMITTED
@pytest.mark.parametrize("bad", [
    dict(progress_rate_short=-0.1),
    dict(backtrack_ratio=0.31),
])
@pytest.mark.parametrize("dist", [NEAR, FAR])
def test_absolute_block_is_immediate_even_near_goal(bad, dist):
    p = make(FakeRF(EX))
    p.exploring = True
    assert run(p, feats(**dict(OK, **bad)), 0, dist) == CM
    assert p.exploring is False


def test_backtrack_threshold_is_strict():
    p = make(FakeRF(EX))
    warm(p)
    f = feats(**dict(OK, backtrack_ratio=0.3))           # 0.3 은 초과가 아니므로 차단 안 됨
    assert [run(p, f, t) for t in (1, 2, 3)] == [CM, CM, EX]


def test_progress_rate_short_zero_is_not_blocked():
    p = make(FakeRF(EX))
    f = feats(**dict(OK, progress_rate_short=0.0))
    assert [run(p, f, t) for t in (0, 1, 2)] == [CM, CM, EX]


# 4. 배회 부적합 (OR): 하나만 넘어도 차단 (목표에서 멀 때)
@pytest.mark.parametrize("bad", [
    dict(yaw_reversal_count=4.0),
    dict(revisit_count=2.0),
    dict(stop_ratio=0.31),
])
def test_or_conditions_block_when_far_from_goal(bad):
    p = make(FakeRF(EX))
    warm(p)
    p.exploring = True
    assert run(p, feats(**dict(OK, **bad)), 1, FAR) == CM
    assert p.exploring is False


def test_or_thresholds_below_limits_do_not_block():
    p = make(FakeRF(EX))
    warm(p)
    f = feats(**dict(OK, yaw_reversal_count=3.0, revisit_count=1.0, stop_ratio=0.3))
    assert [run(p, f, t, FAR) for t in (1, 2, 3)] == [CM, CM, EX]


# 5. 근방 예외: 목표 근방이면 배회 부적합 조건을 무시한다 (절대 차단은 그대로)
@pytest.mark.parametrize("bad", [
    dict(yaw_reversal_count=4.0),
    dict(revisit_count=2.0),
    dict(stop_ratio=0.5),
])
def test_near_goal_ignores_or_conditions(bad):
    p = make(FakeRF(EX))
    warm(p)
    f = feats(**dict(OK, **bad))
    assert [run(p, f, t, NEAR) for t in (1, 2, 3)] == [CM, CM, EX]


def test_near_goal_boundary_is_inclusive():
    p = make(FakeRF(EX))
    warm(p)
    f = feats(**dict(OK, yaw_reversal_count=5.0))
    assert [run(p, f, t, 300.0) for t in (1, 2, 3)] == [CM, CM, EX]   # near_goal_cm(300) 이하이면 근방
    p2 = make(FakeRF(EX))
    warm(p2)
    assert [run(p2, f, t, 300.1) for t in (1, 2, 3)] == [CM, CM, CM]  # 초과이면 차단


def test_near_goal_does_not_exempt_absolute_blocks():
    p = make(FakeRF(EX))
    warm(p)
    p.exploring = True
    assert run(p, feats(**dict(OK, progress_rate_short=-0.2)), 1, NEAR) == CM


def test_no_goal_distance_means_not_near():
    p = make(FakeRF(EX))
    warm(p)
    p.exploring = True
    f = feats(**dict(OK, yaw_reversal_count=5.0))
    assert p.predict(f, now=1, goal_distance_cm=None) == CM


# 6. 시간 제한: 마지막 POI 접근 이후 poi_timeout_sec 이상 경과하면 COMMITTED
def test_timeout_reverts_to_committed_after_no_poi_approach():
    p = make(FakeRF(EX), poi_timeout_sec=10.0)
    for t in range(3):                                     # 0,1,2초에 접근 → 배회 진입
        run(p, feats(**OK), t)
    assert p.exploring is True
    quiet = feats(progress_rate_short=0.3)                 # 접근 없이 진행만 함
    assert run(p, quiet, 11.0) == EX                       # 마지막 접근 2초 → 9초 경과
    assert run(p, quiet, 12.0) == CM                       # 10초 경과 → 복귀


def test_timeout_resets_when_poi_approached_again():
    p = make(FakeRF(EX), poi_timeout_sec=10.0)
    for t in range(3):
        run(p, feats(**OK), t)
    run(p, feats(**OK), 9.0)                               # 접근 갱신 → 기준 시각 9초
    assert run(p, feats(progress_rate_short=0.3), 15.0) == EX   # 6초만 경과


def test_no_poi_approach_ever_blocks_exploring():
    p = make(FakeRF(EX))
    quiet = feats(progress_rate_short=0.3)
    assert [run(p, quiet, t) for t in range(5)] == [CM] * 5


def test_timeout_blocks_reentry_until_next_approach():
    p = make(FakeRF(EX), poi_timeout_sec=5.0)
    quiet = feats(progress_rate_short=0.3)
    for t in range(3):
        run(p, feats(**OK), t)                             # 배회 진입
    assert run(p, quiet, 8.0) == CM                        # 2초 기준 6초 경과 → 복귀
    assert run(p, quiet, 9.0) == CM                        # RF는 계속 EXPLORING이지만 차단 유지
    assert run(p, feats(**OK), 10.0) == CM                 # 접근 재개: enter 디바운스 1틱째
    assert run(p, feats(**OK), 11.0) == CM
    assert run(p, feats(**OK), 12.0) == EX                 # 3틱 연속 통과 후 재진입


# 7. now가 없으면 명시적으로 실패
def test_now_is_required():
    p = make(FakeRF(EX))
    with pytest.raises(ValueError, match="now"):
        p.predict(feats(**APPROACH))


# 8. for_session은 RF·설정은 공유하고 상태는 분리
def test_for_session_gets_fresh_state_but_shares_rf():
    rf = FakeRF(EX)
    base = make(rf)
    s1, s2 = base.for_session(), base.for_session()
    assert s1.rf is rf and s2.rf is rf
    for t in range(3):
        run(s1, feats(**OK), t)
    assert s1.exploring is True and s2.exploring is False


# 9. 설정 검증
def test_hybrid_section_is_validated():
    cfg = load_rule_config(DEFAULT_CONFIG)
    with pytest.raises(RuleConfigError, match="hybrid"):
        validate_hybrid_config({"explore": {}, "progress": {}}, "x")
    with pytest.raises(RuleConfigError, match="poi_timeout_sec"):
        validate_hybrid_config(dict(cfg, hybrid={"poi_timeout_sec": 0, "near_goal_cm": 500.0}), "x")
    with pytest.raises(RuleConfigError, match="near_goal_cm"):
        validate_hybrid_config(dict(cfg, hybrid={"poi_timeout_sec": 5.0, "near_goal_cm": -1}), "x")
    with pytest.raises(RuleConfigError, match="near_goal_cm"):
        validate_hybrid_config(dict(cfg, hybrid={"poi_timeout_sec": 5.0}), "x")

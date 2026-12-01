# tests/test_rule_predictor.py
# 규칙 기반 Intent 예측기. 실제 파일럿 데이터 없이 합성 피처 dict만 사용한다.
import json
import math

import pytest
from fastapi.testclient import TestClient

from app import main, features
from app.rule_predictor import RuleBasedPredictor, RuleConfigError, load_rule_config, DEFAULT_CONFIG
from app.session import Session

CM, EX = "COMMITTED", "EXPLORING"
EXPLORE = dict(other_poi_approach_rate=80.0, path_straightness=0.9, stop_ratio=0.1)
BROKEN = dict(EXPLORE, path_straightness=0.2)


def feats(**over):
    f = dict.fromkeys(features.FEATURE_NAMES, 0.0)
    f.update(over)
    return f


def run(p, *inputs):
    return [p.predict(f) for f in inputs]


@pytest.fixture
def p():
    return RuleBasedPredictor()


# 1
def test_exploring_after_three_ticks(p):
    assert run(p, *[feats(**EXPLORE)] * 4) == [CM, CM, EX, EX]


# 2, 3
@pytest.mark.parametrize("veto", [dict(yaw_reversal_count=4.0), dict(revisit_count=2.0)])
def test_veto_cancels_exploring(p, veto):
    assert run(p, *[feats(**EXPLORE, **veto)] * 5) == [CM] * 5


def test_just_below_veto_still_exploring(p):
    f = feats(**EXPLORE, yaw_reversal_count=3.0, revisit_count=1.0)
    assert run(p, f, f, f)[-1] == EX


# 4
def test_progress_only(p):
    assert run(p, *[feats(progress_rate=50.0, backtrack_ratio=0.1)] * 5) == [CM] * 5


# 5
def test_default_committed(p):
    assert run(p, *[feats()] * 5) == [CM] * 5


def test_exploring_beats_progress(p):
    f = feats(**EXPLORE, progress_rate=50.0, backtrack_ratio=0.0)   # 1·2 통과 시 3번보다 배회 우선
    assert run(p, f, f, f)[-1] == EX


# 6
def test_entry_interrupted_resets_counter(p):
    d, b = feats(**EXPLORE), feats(**BROKEN)
    assert run(p, d, d, b, d, d) == [CM] * 5
    assert p.predict(d) == EX


# 7
def test_exit_needs_two_ticks(p):
    d, b = feats(**EXPLORE), feats(**BROKEN)
    assert run(p, d, d, d) == [CM, CM, EX]
    assert run(p, b, d, b, d) == [EX] * 4                  # 한 tick 흔들림으로는 해제되지 않음
    assert run(p, b, b) == [EX, CM]                        # 2 tick 연속이면 해제
    assert run(p, d, d, d) == [CM, CM, EX]                 # 다시 3틱 필요


# 8
def test_missing_and_nan(p):
    f = feats(**EXPLORE)
    f["stop_ratio"] = math.nan                             # → 0.0 (조건 통과)
    del f["yaw_reversal_count"]
    f["revisit_count"] = None
    assert run(p, f, f, f) == [CM, CM, EX]
    p.reset()                                              # 해제 디바운스 없이 기본값 확인
    assert p.predict({}) == CM
    nan_all = dict.fromkeys(features.FEATURE_NAMES, math.nan)
    assert p.predict(nan_all) == CM
    for x in (f, {}, nan_all, feats(**EXPLORE, revisit_count=5.0)):
        assert 0.0 <= p.score(x) <= 1.0


def test_score(p):
    assert p.score(feats(**EXPLORE)) == 1.0
    assert p.score(feats(**EXPLORE, revisit_count=2.0)) == 0.0
    assert p.score(feats(**BROKEN)) == pytest.approx(2 / 3)
    before = (p.exploring, p.enter_ticks, p.exit_ticks)
    p.score(feats(**EXPLORE))
    assert (p.exploring, p.enter_ticks, p.exit_ticks) == before                         # score는 디바운스 상태를 바꾸지 않음


# 9
def _write(tmp_path, cfg):
    path = tmp_path / "cfg.json"
    path.write_text(json.dumps(cfg), encoding="utf-8")
    return path


def _base():
    return json.loads(DEFAULT_CONFIG.read_text(encoding="utf-8"))


def test_default_config_loads():
    cfg = load_rule_config()
    assert cfg["explore"]["enter_consecutive_ticks"] == 3
    assert cfg["explore"]["exit_consecutive_ticks"] == 2


def test_config_missing_file(tmp_path):
    with pytest.raises(RuleConfigError, match="없습니다"):
        RuleBasedPredictor(tmp_path / "nope.json")


def test_config_bad_json(tmp_path):
    path = tmp_path / "cfg.json"
    path.write_text("{", encoding="utf-8")
    with pytest.raises(RuleConfigError, match="JSON"):
        RuleBasedPredictor(path)


def test_config_missing_key(tmp_path):
    cfg = _base()
    del cfg["explore"]["veto_revisit_min"]
    with pytest.raises(RuleConfigError, match=r"explore\.veto_revisit_min"):
        RuleBasedPredictor(_write(tmp_path, cfg))


def test_config_missing_section(tmp_path):
    cfg = _base()
    del cfg["progress"]
    with pytest.raises(RuleConfigError, match="progress"):
        RuleBasedPredictor(_write(tmp_path, cfg))


@pytest.mark.parametrize("section,key,value", [
    ("explore", "path_straightness_min", "0.7"),
    ("explore", "stop_ratio_max", True),
    ("explore", "veto_yaw_reversal_min", 4.5),
    ("explore", "enter_consecutive_ticks", 0),
    ("explore", "exit_consecutive_ticks", 0),
    ("progress", "backtrack_ratio_max", None),
])
def test_config_bad_type(tmp_path, section, key, value):
    cfg = _base()
    cfg[section][key] = value
    with pytest.raises(RuleConfigError, match=rf"{section}\.{key}"):
        RuleBasedPredictor(_write(tmp_path, cfg))


# 10
def test_make_predictor_rule():
    assert isinstance(main.make_predictor("model", "rule"), RuleBasedPredictor)
    assert main.make_predictor("external", "rule") is None
    assert main.make_predictor("external", "rf") is None


def test_invalid_intent_model():
    with pytest.raises(ValueError, match="INTENT_MODEL"):
        main._check_choice("INTENT_MODEL", "svm", ("rf", "rule"))


def test_session_uses_own_rule_instance():
    shared = main.make_predictor("model", "rule")
    s1, s2 = Session("A"), Session("B")
    s1.update_intent(shared)
    s2.update_intent(shared)
    assert isinstance(s1._intent_model, RuleBasedPredictor)
    assert s1._intent_model is not shared and s1._intent_model is not s2._intent_model


# 11
def test_change_goal_resets_counter():
    s = Session("A")
    s.update_intent(RuleBasedPredictor())
    m = s._intent_model
    m.predict(feats(**EXPLORE)); m.predict(feats(**EXPLORE))
    assert m.enter_ticks == 2
    s.change_goal("X")
    assert m.enter_ticks == 0 and m.exploring is False


def _frame(seq, sid):
    return {"session_id": sid, "sequence": seq, "timestamp": float(seq),
            "position": {"x": 100.0 * seq, "y": 0, "z": 0},
            "velocity_cm_s": {"x": 100.0, "y": 0, "z": 0},
            "camera_yaw": 0, "camera_pitch": 0, "region_id": "R",
            "poi_nav_distance_cm": {"Tower": 3000.0 - 100.0 * seq}}


def test_session_reset_clears_counter_and_sessions_isolated(monkeypatch):
    monkeypatch.setattr(main, "INTENT_SOURCE", "model")
    monkeypatch.setattr(main, "predictor", RuleBasedPredictor())
    client = TestClient(main.app)
    for sid in ("RULE_A", "RULE_B"):
        client.post(f"/v1/session/{sid}/reset")
    client.post("/v1/telemetry", json=_frame(1, "RULE_A"))
    client.post("/v1/telemetry", json=_frame(1, "RULE_B"))

    a = main.store.find("RULE_A")._intent_model
    b = main.store.find("RULE_B")._intent_model
    a.enter_ticks = 2
    assert b.enter_ticks == 0                              # 세션끼리 카운터 공유 안 함

    client.post("/v1/session/RULE_A/reset")
    client.post("/v1/telemetry", json=_frame(1, "RULE_A"))
    assert main.store.find("RULE_A")._intent_model.enter_ticks == 0
    for sid in ("RULE_A", "RULE_B"):
        client.post(f"/v1/session/{sid}/reset")

# tests/test_api.py
# model 모드 테스트는 predictor를 고정 라벨 예측기로 바꿔 결과를 결정적으로 만든다.
import pytest
from fastapi.testclient import TestClient
from app import main

client = TestClient(main.app)


class FixedPredictor:
    def __init__(self, label):
        self.label = label

    def predict(self, feats, now=None, goal_distance_cm=None, nearest_poi_nav_distance_cm=None):
        return self.label


def frame(seq, sid="TEST", objective="Tower"):
    """Tower 쪽으로 초당 100cm씩 다가가는 frame. objective는 추적 중인 퀘스트 목표(Goal의 출처)."""
    return {"session_id": sid, "sequence": seq, "timestamp": float(seq),
            "position": {"x": 100.0 * seq, "y": 0, "z": 0},
            "velocity_cm_s": {"x": 100.0, "y": 0, "z": 0},
            "camera_yaw": 0, "camera_pitch": 0,
            "region_id": "Forest_North",
            "current_objective_id": objective,
            "poi_nav_distance_cm": {"Tower": 2000.0 - 100.0 * seq, "Ruins": 3000.0}}


def post(seq, sid="TEST"):
    r = client.post("/v1/telemetry", json=frame(seq, sid))
    assert r.status_code == 200
    return r.json()


@pytest.fixture(autouse=True)
def fresh(monkeypatch):
    monkeypatch.setattr(main, "INTENT_SOURCE", "model")
    monkeypatch.setattr(main, "predictor", FixedPredictor("COMMITTED"))
    client.post("/v1/session/TEST/reset")


def test_health():
    r = client.get("/health")
    assert r.status_code == 200 and r.json() == {"status": "ok"}


def test_roundtrip_has_all_fields():
    res = post(1)
    assert res["sequence"] == 1 and res["accepted"] is True
    assert set(res) == {"accepted", "sequence", "intent", "lostness"}
    assert set(res["intent"]) == {"mode", "goal_id", "goal_epoch"}
    assert set(res["lostness"]) == {"enabled", "goal_id", "goal_epoch", "lost_score",
                                    "is_lost", "in_grace_period", "reason"}


def test_duplicate_rejected():
    post(5)
    res = post(5)
    assert res["accepted"] is False and res["sequence"] == 5
    assert post(4)["accepted"] is False                  # 지연 frame


def test_bad_json():
    assert client.post("/v1/telemetry", json={"session_id": "TEST"}).status_code == 422
    old = {**frame(1), "speed_cm_s": 135.0}              # 구버전 필드
    assert client.post("/v1/telemetry", json=old).status_code == 422


def test_exploring_disabled():
    res = client.post("/v1/telemetry", json=frame(1, objective="")).json()   # 추적 퀘스트 없음 = 목표 없음
    assert res["intent"] == {"mode": "EXPLORING", "goal_id": None, "goal_epoch": 0}
    assert res["lostness"]["enabled"] is False and res["lostness"]["reason"] == "exploring"


def test_goal_change_grace():
    post(1)
    res = post(2)
    assert res["intent"] == {"mode": "COMMITTED", "goal_id": "Tower", "goal_epoch": 1}
    assert res["lostness"]["in_grace_period"] is True
    assert res["lostness"]["reason"] == "grace_period"


def test_warming_up_then_evaluated():
    # seq1은 추적 퀘스트 없음, seq2(t=2)부터 Tower 추적 → Goal 확정 시점 t=2, grace는 t<7
    results = {}
    for seq in range(1, 9):
        r = client.post("/v1/telemetry", json=frame(seq, objective="" if seq == 1 else "Tower"))
        assert r.status_code == 200
        results[seq] = r.json()
    assert results[6]["lostness"]["in_grace_period"] is True
    assert results[7]["lostness"]["reason"] == "warming_up"      # window 5초 < 6초
    last = results[8]["lostness"]
    # Goal로 곧장 이동(100cm/s), 재방문·후진·정지·카메라 회전 없음 → LostScore 0
    assert last["reason"] == "evaluated" and last["lost_score"] == 0.0 and last["is_lost"] is False


def test_exploring_keeps_reference_goal(monkeypatch):
    post(1); post(2)                                     # seq2에 Tower로 COMMITTED
    monkeypatch.setattr(main, "predictor", FixedPredictor("EXPLORING"))
    res = post(3)
    assert res["intent"] == {"mode": "EXPLORING", "goal_id": None, "goal_epoch": 1}
    assert res["lostness"]["enabled"] is False and res["lostness"]["reason"] == "exploring"
    assert main.store.find("TEST").goal_id == "Tower"   # 내부 기준 Goal은 유지


def test_return_from_exploring_restarts_grace(monkeypatch):
    for seq in range(1, 10):
        post(seq)                                        # seq9: evaluated 상태
    monkeypatch.setattr(main, "predictor", FixedPredictor("EXPLORING"))
    post(10); post(11)
    monkeypatch.setattr(main, "predictor", FixedPredictor("COMMITTED"))
    res = post(12)
    # 같은 Goal로 복귀: epoch는 그대로, Lostness는 grace부터 다시 시작
    assert res["intent"] == {"mode": "COMMITTED", "goal_id": "Tower", "goal_epoch": 1}
    assert res["lostness"]["in_grace_period"] is True and res["lostness"]["reason"] == "grace_period"


def test_exploring_detour_target_does_not_take_goal(monkeypatch):
    post(1); post(2)                                     # Tower로 COMMITTED
    monkeypatch.setattr(main, "predictor", FixedPredictor("EXPLORING"))
    for seq in range(3, 8):                              # Tower는 멀어지고 Ruins로 다가감
        f = frame(seq)
        f["poi_nav_distance_cm"] = {"Tower": 1800.0 + 100.0 * seq, "Ruins": 3000.0 - 100.0 * seq}
        assert client.post("/v1/telemetry", json=f).status_code == 200
    s = main.store.find("TEST")
    assert s.goal_id == "Tower" and s.goal_epoch == 1
    assert s.current_features()["other_poi_approach_rate"] > 0  # 배회 신호가 Tower 기준으로 유지됨


def test_goal_follows_tracked_quest_not_poi_distances():
    # 두 POI가 번갈아 가까워져도(candidate_goal이 흔들리는 상황) 추적 퀘스트 Tower가 Goal로 유지돼야 한다
    post(1); post(2)
    for seq in range(3, 12):
        f = frame(seq)
        near_ruins = (seq % 4) in (2, 3)
        f["poi_nav_distance_cm"] = {"Tower": 1800.0 - 30.0 * seq - (200 if near_ruins else 0),
                                    "Ruins": 1000.0 - 30.0 * seq + (200 if near_ruins else 0)}
        assert client.post("/v1/telemetry", json=f).status_code == 200
    s = main.store.find("TEST")
    assert s.goal_id == "Tower" and s.goal_epoch == 1


def test_goal_switches_when_tracked_quest_changes():
    post(1); post(2)                                     # Tower 추적
    f = frame(3, objective="Ruins")
    assert client.post("/v1/telemetry", json=f).status_code == 200
    s = main.store.find("TEST")
    assert s.goal_id == "Ruins" and s.goal_epoch == 2


def test_reset_reproducible():
    first = [post(s) for s in range(1, 10)]
    client.post("/v1/session/TEST/reset")
    assert [post(s) for s in range(1, 10)] == first


def test_state_endpoint():
    post(1)
    st = client.get("/v1/state/TEST").json()
    assert st["last_sequence"] == 1 and st["window_frames"] == 1
    assert client.get("/v1/state/NOPE").status_code == 404


def test_intent_endpoints_need_external_mode():
    msg = {"session_id": "TEST", "based_on_sequence": 0, "timestamp": 0.0,
           "mode": "EXPLORING", "goal_id": None, "goal_epoch": 0}
    assert client.post("/v1/intent/state", json=msg).status_code == 409


def test_external_goal_injection(monkeypatch):
    monkeypatch.setattr(main, "INTENT_SOURCE", "external")
    post(1)
    gc = {"session_id": "TEST", "based_on_sequence": 1, "timestamp": 1.0,
          "old_goal_id": None, "new_goal_id": "Ruins", "goal_epoch": 1}
    assert client.post("/v1/intent/goal-changed", json=gc).json()["accepted"] is True
    res = post(2)
    assert res["intent"] == {"mode": "COMMITTED", "goal_id": "Ruins", "goal_epoch": 1}
    assert res["lostness"]["in_grace_period"] is True
    # 같은 epoch 재주입 / 오래된 sequence 주입은 무시
    assert client.post("/v1/intent/goal-changed", json=gc).json()["accepted"] is False
    stale = {"session_id": "TEST", "based_on_sequence": 0, "timestamp": 0.0,
             "mode": "COMMITTED", "goal_id": "Tower", "goal_epoch": 2}
    assert client.post("/v1/intent/state", json=stale).json()["accepted"] is False


def test_goal_progress_retreat_then_missing_route(monkeypatch):
    from app import lostness
    from lostness.config import AlgorithmType, LostnessConfig
    from lostness.runtime import LostnessRuntime

    monkeypatch.setattr(lostness, "_runtime", LostnessRuntime(LostnessConfig(algorithm=AlgorithmType.GOAL_PROGRESS)))
    monkeypatch.setattr(main, "INTENT_SOURCE", "external")
    post(1)
    change = {"session_id": "TEST", "based_on_sequence": 1, "timestamp": 1.0,
              "old_goal_id": None, "new_goal_id": "Tower", "goal_epoch": 1}
    assert client.post("/v1/intent/goal-changed", json=change).json()["accepted"]
    for seq in range(2, 10):
        sample = frame(seq)
        sample["camera_yaw"] = 90 * seq % 360
        sample["poi_nav_distance_cm"]["Tower"] = 2000.0 + 200.0 * seq
        response = client.post("/v1/telemetry", json=sample)
        assert response.status_code == 200
    assert response.json()["lostness"] == {
        "enabled": True, "goal_id": "Tower", "goal_epoch": 1, "lost_score": 1.0,
        "is_lost": True, "in_grace_period": False, "reason": "evaluated",
    }
    missing = frame(10)
    missing["poi_nav_distance_cm"]["Tower"] = -1.0
    lostness = client.post("/v1/telemetry", json=missing).json()["lostness"]
    assert not lostness["enabled"] and not lostness["is_lost"]
    assert lostness["reason"] == "warming_up"
    assert post(11)["lostness"]["enabled"] is False

# tests/test_api.py
# model 모드 테스트는 predictor를 고정 라벨 예측기로 바꿔 결과를 결정적으로 만든다.
import pytest
from fastapi.testclient import TestClient
from app import main

client = TestClient(main.app)


class FixedPredictor:
    def __init__(self, label):
        self.label = label

    def predict(self, feats):
        return self.label


def frame(seq, sid="TEST"):
    """Tower 쪽으로 초당 100cm씩 다가가는 frame"""
    return {"session_id": sid, "sequence": seq, "timestamp": float(seq),
            "position": {"x": 100.0 * seq, "y": 0, "z": 0},
            "velocity_cm_s": {"x": 100.0, "y": 0, "z": 0},
            "camera_yaw": 0, "camera_pitch": 0,
            "region_id": "Forest_North",
            "poi_nav_distance_cm": {"Tower": 2000.0 - 100.0 * seq, "Ruins": 3000.0}}


def post(seq, sid="TEST"):
    r = client.post("/v1/telemetry", json=frame(seq, sid))
    assert r.status_code == 200
    return r.json()


@pytest.fixture(autouse=True)
def fresh(monkeypatch):
    monkeypatch.setattr(main, "INTENT_SOURCE", "model")
    monkeypatch.setattr(main, "predictor", FixedPredictor("GOAL_PROGRESS"))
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
    res = post(1)                                        # 1 frame으로는 Goal 후보 없음
    assert res["intent"] == {"mode": "EXPLORING", "goal_id": None, "goal_epoch": 0}
    assert res["lostness"]["enabled"] is False and res["lostness"]["reason"] == "exploring"


def test_goal_change_grace():
    post(1)
    res = post(2)
    assert res["intent"] == {"mode": "COMMITTED", "goal_id": "Tower", "goal_epoch": 1}
    assert res["lostness"]["in_grace_period"] is True
    assert res["lostness"]["reason"] == "grace_period"


def test_warming_up_then_evaluated():
    results = {seq: post(seq) for seq in range(1, 9)}   # seq2(t=2)에 Goal 확정 → grace는 t<7
    assert results[6]["lostness"]["in_grace_period"] is True
    assert results[7]["lostness"]["reason"] == "warming_up"      # window 5초 < 6초
    last = results[8]["lostness"]
    # Goal로 곧장 이동(100cm/s), 재방문·후진·정지·카메라 회전 없음 → LostScore 0
    assert last["reason"] == "evaluated" and last["lost_score"] == 0.0 and last["is_lost"] is False


def test_detour_keeps_goal(monkeypatch):
    post(1); post(2)
    monkeypatch.setattr(main, "predictor", FixedPredictor("INTENTIONAL_DETOUR"))
    res = post(3)
    assert res["intent"] == {"mode": "COMMITTED", "goal_id": "Tower", "goal_epoch": 1}
    assert res["lostness"]["enabled"] is False and res["lostness"]["reason"] == "detour"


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

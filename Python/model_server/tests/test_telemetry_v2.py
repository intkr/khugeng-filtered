import json
import math
import csv
from pathlib import Path

from app.schemas import TelemetryFrame
from app.features import compute_features


def payload():
    return dict(schema_version=2, session_id="v2-test", sequence=1, timestamp=1.25,
                session_elapsed_seconds=1.25, timestamp_utc="2026-11-22T00:00:00Z",
                world_elapsed_seconds=17.5, position=dict(x=0, y=0, z=0),
                velocity_cm_s=dict(x=300, y=400, z=0), speed_cm_s=500,
                horizontal_speed_cm_s=500, camera_yaw=0, camera_pitch=0, camera_roll=0,
                region_id="", current_objective_id='OBJ_"cafe"',
                poi_nav_distance_cm={'OBJ_"cafe"': 350}, objective_distance_cm=100,
                nav_path_distance_cm=350, nav_path_status="valid", nav_query_age_seconds=0,
                nav_goal_cm=dict(x=100, y=0, z=0), scenario_id="trial_01",
                scenario_condition="wayfinding", scenario_step_index=0,
                scenario_phase="destination", self_reported_lost=True, lost_segment_id=1)


def test_v2_contract_accepts_shared_fields():
    f = TelemetryFrame.model_validate(payload())
    assert f.timestamp == f.session_elapsed_seconds
    assert f.poi_nav_distance_cm[f.current_objective_id] == 350
    assert f.objective_distance_cm == 100
    assert f.self_reported_lost and f.scenario_condition == "wayfinding"


def test_failed_navigation_has_no_fake_distance():
    p = payload()
    p.update(poi_nav_distance_cm={}, nav_path_distance_cm=-1, nav_path_status="goal_off_navmesh", nav_goal_cm=None)
    f = TelemetryFrame.model_validate(p)
    assert not f.poi_nav_distance_cm and f.nav_path_distance_cm == -1


def test_participant_labels_do_not_leak_into_model_features():
    frames = [TelemetryFrame.model_validate({**payload(), "sequence": i, "timestamp": float(i)}) for i in range(3)]
    relabeled = [f.model_copy(update={"self_reported_lost": False, "scenario_condition": "directed", "lost_segment_id": 0}) for f in frames]
    goal = frames[0].current_objective_id
    assert compute_features(frames, goal) == compute_features(relabeled, goal)


def test_cpp_sample_roundtrip_when_fixture_available():
    # Produced by Khugeng.Telemetry.SampleContract, using the actual C++ serializers.
    artifact = Path(__file__).resolve().parents[3] / "Saved/Automation/TelemetryContract"
    if not (artifact / "sample.json").exists():
        import pytest
        pytest.skip("Run Khugeng.Telemetry.SampleContract to generate the C++ fixture")
    raw = json.loads((artifact / "sample.json").read_text(encoding="utf-8-sig"))
    f = TelemetryFrame.model_validate(raw)
    with (artifact / "sample.csv").open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == 1 and len(rows[0]) == 36 and None not in rows[0]
    c = rows[0]
    assert c["current_objective_name"] == f.current_objective_name
    assert c["current_objective_id"] == f.current_objective_id
    assert float(c["nav_path_distance_cm"]) == f.poi_nav_distance_cm[f.current_objective_id]
    assert float(c["session_elapsed_seconds"]) == f.timestamp
    assert c["session_id"] == f.session_id and int(c["sequence"]) == f.sequence
    assert float(c["velocity_x_cm_s"]) == f.velocity_cm_s.x
    assert math.isclose(float(c["speed_cm_s"]), f.speed_cm_s, rel_tol=0, abs_tol=1e-6)
    assert c["self_reported_lost"] == "true" and f.self_reported_lost
    from fastapi.testclient import TestClient
    from app.main import app
    with TestClient(app) as client:
        client.post(f"/v1/session/{f.session_id}/reset")
        reply = client.post("/v1/telemetry", json=raw)
    assert reply.status_code == 200
    assert reply.json()["accepted"] is True


def test_cpp_toggle_segments_when_fixture_available():
    artifact = Path(__file__).resolve().parents[3] / "Saved/Automation/TelemetrySegments"
    if not (artifact / "full.csv").exists():
        import pytest
        pytest.skip("Run Khugeng.Telemetry.LostSegments to generate the session fixture")
    def read(name):
        with (artifact / name).open(encoding="utf-8-sig", newline="") as f:
            return list(csv.DictReader(f))
    full, lost, labels = read("full.csv"), read("lost.csv"), read("labels.csv")
    assert lost == [r for r in full if r["self_reported_lost"] == "true"]
    assert {r["lost_segment_id"] for r in lost} == {"1", "2"}
    assert [r["event"] for r in labels] == ["lost_start", "lost_end", "lost_start", "lost_end"]
    assert labels[-1]["reason"] == "session_stopped"
    assert len({r["sequence"] for r in full}) == len(full)
    assert len({r["session_id"] for r in full + lost}) == 1

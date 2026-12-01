import csv
import json
import tempfile
import unittest
from pathlib import Path

from check_recordings import check_recording


class RecordingChecks(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.path = self.root / "telemetry_test.csv"

    def samples(self, times, **overrides):
        row = dict(session_elapsed_seconds=0, player_x_cm=0, player_y_cm=0, player_z_cm=0,
                   objective_distance_cm=-1, nav_path_distance_cm=-1, current_objective_id="",
                   camera_pitch_deg=0, camera_yaw_deg=0, camera_roll_deg=0, total_distance_cm=0)
        row.update(overrides)
        with self.path.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(row))
            writer.writeheader()
            writer.writerows(dict(row, session_elapsed_seconds=t) for t in times)

    def events(self, entries):
        with (self.root / "quest_events_test.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.writer(stream)
            writer.writerow(["session_elapsed_seconds", "event"])
            writer.writerows(entries)

    def test_known_pause_is_not_a_dropout(self):
        self.samples([0.1, 0.2, 10.2, 10.3])
        self.events([(0, "recording_started"), (.25, "recording_paused"),
                     (10.15, "recording_resumed"), (10.4, "recording_stopped")])
        result = check_recording(self.path)
        self.assertEqual(result["errors"], [])
        self.assertEqual(result["metrics"]["unexpected_gaps"], [])
        self.assertEqual(result["metrics"]["pause_count"], 1)

    def test_pause_cannot_hide_an_unrelated_dropout(self):
        self.samples([0, 10])
        self.events([(1, "recording_paused"), (2, "recording_resumed")])
        self.assertEqual(check_recording(self.path)["metrics"]["unexpected_gaps"][0]["unpaused_seconds"], 9)

    def test_sampling_while_paused_is_error(self):
        self.samples([0, 1, 2])
        self.events([(.5, "recording_paused"), (1.5, "recording_resumed")])
        self.assertIn("samples were recorded during a pause", check_recording(self.path)["errors"])

    def test_free_roam_negative_distance_is_normal(self):
        self.samples([0, .1])
        result = check_recording(self.path)
        self.assertIsNone(result["metrics"]["navigation_failure_ratio"])
        self.assertEqual(result["metrics"]["missing_objective_id_samples"], 0)

    def test_missing_navigation_with_objective_is_reported(self):
        self.samples([0, .1], current_objective_id="goal", objective_distance_cm=100)
        self.assertEqual(check_recording(self.path)["metrics"]["navigation_failure_ratio"], 1)

    def test_bad_timestamps_and_nan_are_rejected(self):
        self.samples([0, 0])
        self.assertTrue(check_recording(self.path)["errors"])
        self.samples([0, float("nan")])
        self.assertTrue(check_recording(self.path)["errors"])

    def test_truncated_csv_is_error(self):
        self.samples([0])
        with self.path.open("a", encoding="utf-8") as stream:
            stream.write("1,2\n")
        self.assertTrue(check_recording(self.path)["errors"])

    def test_complete_session_metadata(self):
        self.samples([0, .1])
        self.events([(0, "recording_started"), (.2, "recording_stopped")])
        metadata = dict(session_id="id", participant_id="P01", scenario_id="S01",
                        experiment_version="v1", status="completed", sample_count=2,
                        event_count=2, telemetry_file=self.path.name, events_file="quest_events_test.csv")
        metadata_path = self.root / "session_test.json"
        metadata_path.write_text(json.dumps(metadata), encoding="utf-8")
        result = check_recording(self.path)
        self.assertEqual(result["errors"], [])
        self.assertEqual(result["warnings"], [])
        metadata["status"] = "recording"
        metadata["sample_count"] = 5
        metadata_path.write_text(json.dumps(metadata), encoding="utf-8")
        self.assertEqual(len(check_recording(self.path)["warnings"]), 2)


if __name__ == "__main__":
    unittest.main()

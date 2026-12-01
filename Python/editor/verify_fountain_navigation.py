"""Replay a recorded route in PIE, including real HISM collision, without saving the map.

Launch with -ExecCmds="py .../verify_fountain_navigation.py" (not a Python commandlet).
Optional environment variable KHUGENG_NAV_REPLAY_CSV selects the input recording.
"""
import collections
import csv
import json
import os
import time
import traceback
from pathlib import Path
import unreal

saved = Path(unreal.Paths.project_saved_dir())
source = Path(os.environ.get("KHUGENG_NAV_REPLAY_CSV", str(saved / "Telemetry/telemetry_20261201_143850_9277DA734627B7CDDC503594041886A9.csv")))
with source.open(encoding="utf-8-sig", newline="") as stream:
    rows = [r for r in csv.DictReader(stream) if r["current_objective_id"]]
level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
unreal.get_default_object(unreal.PlayerTelemetrySubsystem).set_editor_property("auto_start", False)
assert level.load_level("/Game/CityPark/Maps/LV_Khu_GEng")
actor_api = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
platform = actor_api.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(-57042.511, 1771.945, -400))
platform.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Cube.Cube"))
platform.static_mesh_component.set_collision_profile_name("NoCollision")
platform.set_actor_scale3d(unreal.Vector(3, 3, .5))
platform.set_editor_property("tags", ["FountainProjectionTestPlatform"])
started = time.monotonic()
ready = None
report = {"source": str(source), "map_saved": False, "samples": []}


def finish():
    output = saved / "Automation/FountainNavFix/verification.json"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    unreal.log("FOUNTAIN_VERIFIED " + str({k: v for k, v in report.items() if k != "samples"}))
    unreal.unregister_slate_post_tick_callback(handle)
    level.editor_request_end_play()
    unreal.SystemLibrary.quit_editor()


def tick(dt):
    global ready
    try:
        if time.monotonic() - started > 180:
            raise RuntimeError("PIE initialization timed out")
        world = unreal.EditorLevelLibrary.get_game_world()
        if not world:
            return
        player = unreal.GameplayStatics.get_player_pawn(world, 0)
        if not player:
            return
        if ready is None:
            ready = time.monotonic()
            return
        if time.monotonic() - ready < 2:
            return
        player.character_movement.set_movement_mode(unreal.MovementMode.MOVE_NONE)
        goals = {str(a.objective_id): a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.QuestObjectiveActor)}
        for goal in goals.values():
            goal.set_editor_property("complete_on_player_overlap", False)
        report["pawn"] = player.get_class().get_path_name()
        counts = collections.defaultdict(lambda: {"samples": 0, "valid": 0, "failed": 0})
        for row in rows:
            goal = goals[row["current_objective_id"]]
            position = [float(row[f"player_{axis}_cm"]) for axis in "xyz"]
            player.set_actor_location(unreal.Vector(*position), False, True)
            result = goal.find_reachable_navigation_goal(player, True)
            point, distance = result if result else (None, -1)
            status = goal.get_navigation_path_status()
            if point and distance > 0:
                sphere = goal.get_editor_property("completion_sphere")
                assert (point - sphere.get_world_location()).length() <= sphere.get_scaled_sphere_radius() + .01
            report["samples"].append({"time": float(row["session_elapsed_seconds"]), "id": row["current_objective_id"], "position": position, "distance_cm": distance, "status": status})
            count = counts[row["current_objective_id"]]
            count["samples"] += 1
            count["valid" if distance >= 0 else "failed"] += 1
        report["per_objective"] = dict(counts)
        report["failures"] = sum(c["failed"] for c in counts.values())
        report["statuses"] = dict(collections.Counter(r["status"] for r in report["samples"]))

        # A 30 m fall must not be silently snapped to a distant floor.
        goal = goals["OBJ_Fountain_02"]
        player.set_actor_location(unreal.Vector(-57042.511, 1771.945, 3000), False, True)
        result = goal.find_reachable_navigation_goal(player, True)
        report["high_above_ground_rejected"] = not result
        assert not result, "Projection exceeded bounded downward trace"

        # The first blocking surface is authoritative: an unmeshed platform
        # cannot be bypassed to select the plaza several metres below it.
        cube = next(a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.StaticMeshActor) if a.actor_has_tag("FountainProjectionTestPlatform"))
        cube.static_mesh_component.set_collision_profile_name("BlockAll")
        player.set_actor_location(unreal.Vector(-57042.511, 1771.945, -48.79), False, True)
        result = goal.find_reachable_navigation_goal(player, True)
        report["unmeshed_platform_rejected"] = not result
        cube.destroy_actor()
        assert not result, "Projection skipped the first blocking surface"
        report["passed"] = report["failures"] == 0
        finish()
    except Exception:
        report["error"] = traceback.format_exc()
        report["passed"] = False
        finish()


handle = unreal.register_slate_post_tick_callback(tick)
level.editor_request_begin_play()

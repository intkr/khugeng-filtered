"""Read-only map check: compare old CSV distances with range-based navigation.

Run using Unreal's PythonScript commandlet. Does not modify logs, maps or assets.
"""
import collections
import csv
import json
from pathlib import Path
import unreal

level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
assert level.load_level("/Game/CityPark/Maps/LV_Khu_GEng")
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
nav_data = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.RecastNavMesh)
goals = {str(a.get_editor_property("objective_id")): a for a in actors.get_all_level_actors()
         if isinstance(a, unreal.QuestObjectiveActor)}
folder = Path(unreal.Paths.project_saved_dir())
logs = sorted((folder / "Telemetry").glob("telemetry_*.csv"), key=lambda p: p.stat().st_mtime, reverse=True)
source = next((p for p in logs if "20261201_044318_" in p.name), logs[0])
with source.open(encoding="utf-8-sig", newline="") as stream:
    rows = list(csv.DictReader(stream))
player = actors.spawn_actor_from_class(unreal.Character, unreal.Vector(0,0,100))
results = []
last_key = None
for row in rows:
    objective_id = row["current_objective_id"]
    if not objective_id or objective_id not in goals:
        continue
    key = (objective_id, int(float(row["session_elapsed_seconds"]) // 5))
    if key == last_key:
        continue
    last_key = key
    player.set_actor_location(unreal.Vector(*[float(row[f"player_{axis}_cm"]) for axis in "xyz"]), False, True)
    goal = goals[objective_id]
    result = goal.find_reachable_navigation_goal(player, True)
    point, distance = result if result else (None, -1)
    if point and distance > 0:
        sphere = goal.get_editor_property("completion_sphere")
        center = sphere.get_world_location()
        radius = sphere.get_scaled_sphere_radius()
        assert (point-center).length() <= radius + .01, "Resolved goal escaped authored range"
        on_nav = [unreal.NavigationSystemV1.project_point_to_navigation(world, point, data, None, unreal.Vector(10,10,30)) for data in nav_data]
        assert any(p is not None for p in on_nav), f"Resolved goal is not on NavMesh: {objective_id}, t={row['session_elapsed_seconds']}, point={point}, nav_data={len(nav_data)}"
    results.append({"quest": row["current_quest"], "objective_id": objective_id,
                    "time": float(row["session_elapsed_seconds"]), "old_cm": float(row["nav_path_distance_cm"]),
                    "range_cm": distance, "goal": [point.x, point.y, point.z] if point else None})
actors.destroy_actor(player)
stats = collections.defaultdict(lambda: {"samples": 0, "old_valid": 0, "range_valid": 0})
for item in results:
    stat = stats[item["objective_id"]]
    stat["samples"] += 1
    stat["old_valid"] += item["old_cm"] >= 0
    stat["range_valid"] += item["range_cm"] >= 0
report = {"source": str(source), "per_objective": dict(stats), "samples": results,
          "old_valid": sum(item["old_cm"] >= 0 for item in results),
          "range_valid": sum(item["range_cm"] >= 0 for item in results), "map_saved": False}
out = folder / "Automation/NavigationRange/map_check.json"
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
assert any(item["old_cm"] < 0 and item["range_cm"] >= 0 for item in results), "No previously failing distance was resolved"
unreal.log(f"NAVIGATION_RANGE_CHECK={out}: {report['old_valid']} -> {report['range_valid']} / {len(results)} valid")

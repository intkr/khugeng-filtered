"""Audit or apply the mixed quest NPC setup in the existing experiment map.

Run with UnrealEditor-Cmd -EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities
-run=pythonscript -script=".../setup_quest_encounters.py [--apply]".
Only --apply saves the map; existing quest objectives and telemetry settings are preserved.
"""
import json
from pathlib import Path
import sys
import unreal

MAP = "/Game/CityPark/Maps/LV_Khu_GEng"
APPLY = "--apply" in sys.argv or "-ApplyQuestEncounters" in unreal.SystemLibrary.get_command_line()
level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
assert level.load_level(MAP), "Could not load experiment map"
actors_api = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
actors = {actor.get_actor_label(): actor for actor in actors_api.get_all_level_actors()}
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
definitions = [actors[f"QG_SIDE_{i:02d}"] for i in range(1, 4)]
main_npcs = [actors[f"QG_MAIN_{i:02d}"] for i in range(1, 4)]
report = {"map": MAP, "applied": APPLY, "npcs": [], "navigation_api": str(unreal.NavigationSystemV1.project_point_to_navigation.__doc__)}
for npc in definitions + main_npcs:
    pos = npc.get_actor_location()
    quest = npc.get_editor_property("quest_to_offer")
    report["npcs"].append({"label": npc.get_actor_label(), "location": [pos.x, pos.y, pos.z], "quest": str(quest.get_editor_property("quest_name")),
                           "objectives": [{"actor": obj.get_name(), "name": str(obj.get_editor_property("objective_name")), "location": str(obj.get_actor_location())}
                                          for obj in quest.get_editor_property("objectives") if obj]})
jogger_class = unreal.load_class(None, "/Game/Dev_Kyungmin/Ambient/Blueprints/BP_Ambient_Jogger_Eric.BP_Ambient_Jogger_Eric_C")
assert jogger_class, "Existing animated jogger template is missing"
jogger = unreal.get_default_object(jogger_class)
mesh = jogger.get_editor_property("mesh").get_editor_property("skeletal_mesh_asset")
run = jogger.get_editor_property("move_animation")
idle = jogger.get_editor_property("idle_animation")
report["animated_source"] = {"mesh": str(mesh), "run": str(run), "idle": str(idle)}

if APPLY:
    assert mesh and run and idle, "Animated jogger needs both idle and movement clips"
    assert mesh.get_editor_property("skeleton") == run.get_editor_property("skeleton") == idle.get_editor_property("skeleton"), "Incompatible encounter animation skeleton"
    assert not run.get_editor_property("enable_root_motion"), "Encounter running clip must be in-place"

    # Place the first stationary side NPC beside the first main fountain, where it
    # is encountered naturally before proceeding to the next cafe. Stay outside
    # the goal's default 2m completion sphere and retain the same objective route.
    placements = []
    for index, goal_index in ((0, 0), (1, 1)):
        main_quest = main_npcs[index].get_editor_property("quest_to_offer")
        first_goal = main_quest.get_editor_property("objectives")[goal_index]
        target = first_goal.get_actor_location() + unreal.Vector(-300, -300, 0)
        projected = unreal.NavigationSystemV1.project_point_to_navigation(world, target, None, None, unreal.Vector(400,400,1200))
        assert projected is not None, f"Cannot place stationary NPC {index + 1} on connected navigation"
        placements.append((definitions[index], projected, first_goal))
    for npc, projected, goal in placements:
        npc.set_actor_location(projected, False, False)
        npc.set_actor_rotation((goal.get_actor_location() - projected).rotator(), False)
        npc.set_editor_property("encounter_template", False)

    # Keep two existing NPCs stationary. Only SIDE_03 becomes the definition for
    # randomly spawned requests while its corresponding main quest is active.
    definitions[1].set_editor_property("encounter_template", False)
    definition = definitions[2]
    definition.set_editor_property("encounter_template", True)
    definition.person_mesh.set_skeletal_mesh_asset(mesh)
    definition.person_mesh.set_relative_transform(jogger.get_editor_property("mesh").get_relative_transform(), False, False)
    # Jogger mesh offset is authored for a Character capsule; QuestGiver root is at feet.
    offset = jogger.get_editor_property("mesh").get_editor_property("relative_location")
    offset.z += jogger.get_editor_property("capsule_component").get_unscaled_capsule_half_height()
    definition.person_mesh.set_relative_location(offset, False, False)
    definition.static_person_mesh.set_static_mesh(None)
    definition.set_editor_property("running_animation", run)
    definition.set_editor_property("idle_animation", idle)
    definition.set_editor_property("talking_animation", None)
    definition.set_editor_property("dialogue_lines", [unreal.Text("잠깐만요! 부탁 하나만 들어주실 수 있을까요?"),
                                                     unreal.Text("조용한 풍경을 찾고 있어요. 잠시 다른 길로 함께 가 주시겠어요?")])
    spawner = actors.get("QE_RANDOM_SIDE_03")
    if spawner is None:
        cls = unreal.load_class(None, "/Script/khugeng.QuestEncounterSpawner")
        spawner = actors_api.spawn_actor_from_class(cls, definition.get_actor_location())
        spawner.set_actor_label("QE_RANDOM_SIDE_03")
    spawner.set_editor_property("npc_definition", definition)
    spawner.set_editor_property("required_main_quest", main_npcs[2].get_editor_property("quest_to_offer"))
    spawner.set_editor_property("require_specific_main_quest", False)
    spawner.set_editor_property("minimum_delay", 20.0)
    spawner.set_editor_property("maximum_delay", 45.0)
    spawner.set_editor_property("random_seed", 3401)
    for npc in definitions + main_npcs:
        npc.set_editor_property("distance_animation_lod", True)
    assert level.save_current_level(), "Failed to save the mixed encounter map"
    report["stationary_locations"] = {npc.get_actor_label(): str(npc.get_actor_location()) for npc in definitions[:2]}
    report["random_encounter"] = {"definition": definition.get_actor_label(), "spawner": spawner.get_actor_label(), "delay_seconds": [20,45], "seed": 3401}

out = Path(unreal.Paths.project_saved_dir()) / "Automation" / "QuestEncounters" / ("setup_applied.json" if APPLY else "setup_audit.json")
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
unreal.log(f"QUEST_ENCOUNTER_SETUP_REPORT={out}")

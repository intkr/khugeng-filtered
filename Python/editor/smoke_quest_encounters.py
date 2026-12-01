"""Exercise real-map navigation and encounter decisions in two disposable PIE sessions.

Launch the editor with PythonScriptPlugin enabled and -ExecutePythonScript=<this file>.
The test accelerates the runtime delay only; it never saves a map or asset.
"""
import json
from pathlib import Path
import time
import traceback
import unreal

unreal.EditorPythonScripting.set_keep_python_script_alive(True)

level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
report_path = Path(unreal.Paths.project_saved_dir()) / "Automation/QuestEncounters/real_map_smoke.json"
state = {"phase": "player", "mode": "decline", "started": time.monotonic(), "sessions": [], "positions": []}
report = {"passed": False, "sessions": state["sessions"], "delay_override_seconds": [2, 3], "map_saved": False}
handle = None


def finish(error=None):
    global handle
    report["passed"] = error is None
    if error:
        report["error"] = error
        report["carrier_positions"] = state["positions"][-20:]
        report["last_issue"] = state.get("last_issue")
        report["carrier_debug"] = state.get("carrier_debug")
        unreal.log_error(error)
    if handle is not None:
        unreal.unregister_slate_post_tick_callback(handle)
        handle = None
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    level.editor_request_end_play()
    unreal.log(f"QUEST_ENCOUNTER_SMOKE_RESULT={report_path} passed={report['passed']}")
    unreal.EditorPythonScripting.set_keep_python_script_alive(False)
    unreal.SystemLibrary.quit_editor()


def tick(delta):
    try:
        now = time.monotonic()
        if now - state["started"] > 240:
            raise RuntimeError(f"Smoke timed out: {state['phase']} / {state.get('last_issue', '')}")
        if now < state.get("next_poll", 0):
            return
        state["next_poll"] = now + .25
        if state["phase"] == "restart":
            if not level.is_in_play_in_editor():
                state["phase"] = "player"
                state["mode"] = "accept"
                state["positions"] = []
                level.editor_request_begin_play()
            return
        world = editor.get_game_world()
        if not world:
            return
        pc = unreal.GameplayStatics.get_player_controller(world, 0)
        pawn = unreal.GameplayStatics.get_player_pawn(world, 0)
        if not pc or not pawn:
            return
        spawners = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.QuestEncounterSpawner)
        if not spawners:
            raise RuntimeError("Applied map has no encounter spawner")
        spawner = spawners[0]
        state["last_issue"] = spawner.get_editor_property("last_issue")
        carriers = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.QuestApproachCharacter)
        interactions = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.QuestInteractionActor)
        if state["phase"] == "player":
            assert not carriers, "Approach character exists before main quest acceptance"
            definition = spawner.get_editor_property("npc_definition")
            assert definition.get_editor_property("hidden"), "Authoring definition must be hidden in game"
            state["quest"] = definition.get_editor_property("quest_to_offer")
            main = spawner.get_editor_property("required_main_quest")
            givers = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.QuestGiverActor)
            main_giver = next(npc for npc in givers if npc.get_editor_property("quest_to_offer") == main)
            ground = unreal.NavigationSystemV1.project_point_to_navigation(world, main_giver.get_actor_location() + unreal.Vector(400,0,200), None, None, unreal.Vector(600,600,1000))
            assert ground is not None, "Player test point has no NavMesh"
            pawn.set_actor_location(ground + unreal.Vector(0,0,100), False, True)
            pc.set_control_rotation(unreal.Rotator(0,0,0))
            spawner.set_editor_property("minimum_delay", 2.0)
            spawner.set_editor_property("maximum_delay", 3.0)
            main.start_quest()
            state["main"] = main
            state["spawn_wait"] = now
            state["phase"] = "approach"
            return
        if state["phase"] == "approach":
            if carriers:
                point = carriers[0].get_actor_location()
                state["positions"].append([point.x, point.y, point.z])
                state["carrier_debug"] = {"velocity": str(carriers[0].get_velocity()), "movement_mode": str(carriers[0].get_editor_property("character_movement").get_editor_property("movement_mode")), "player": str(pawn.get_actor_location())}
                state["carrier_debug"]["visuals"] = [str(actor.get_actor_location()) for actor in carriers[0].get_attached_actors()]
                controller = carriers[0].get_controller()
                state["carrier_debug"]["ai_status"] = str(controller.get_move_status()) if controller and hasattr(controller, "get_move_status") else "unavailable"
            if spawner.get_editor_property("encounter_resolved"):
                assert pc.is_move_input_ignored(), "Arrival did not lock input for conversation"
                assert not state["quest"].get_editor_property("quest_active"), "NPC auto-accepted before a decision"
                assert len(state["positions"]) > 1, "Encounter did not navigate over multiple updates"
                positions = state["positions"]
                travel = sum(sum((b[i]-a[i])**2 for i in range(3))**.5 for a,b in zip(positions, positions[1:]))
                assert travel > 300, f"Approach did not travel enough: {travel}cm"
                state["session_report"] = {"decision": state["mode"], "approach_travel_cm": travel,
                                           "sampled_carrier_positions": len(positions), "auto_dialogue": True}
                state["phase"] = "decision"
                state["dialogue_steps"] = 0
            elif now - state["spawn_wait"] > 55:
                raise RuntimeError(f"No arriving NPC: {state['last_issue']}; carriers={len(carriers)}")
            return
        if state["phase"] == "decision":
            interaction = interactions[0]
            if state["dialogue_steps"] < 2:
                interaction.interact()
                state["dialogue_steps"] += 1
                return
            if state["mode"] == "decline":
                interaction.reject_quest()
                assert not state["quest"].get_editor_property("quest_active"), "Declined quest became active"
            else:
                interaction.interact()
                assert state["quest"].get_editor_property("quest_active"), "Explicit accept did not activate quest"
            assert not pc.is_move_input_ignored(), "Decision did not restore movement"
            assert not pc.is_look_input_ignored(), "Decision did not restore view input"
            assert state["main"].get_editor_property("quest_active"), "Encounter destroyed main quest progress"
            state["depart_at"] = now
            state["phase"] = "depart"
            return
        if state["phase"] == "depart":
            if carriers:
                assert now - state["depart_at"] < 22, "Encounter character was not cleaned up"
                return
            state["session_report"]["cleanup"] = True
            state["session_report"]["main_preserved"] = True
            state["sessions"].append(state["session_report"])
            if state["mode"] == "decline":
                state["phase"] = "restart"
                level.editor_request_end_play()
            else:
                finish()
    except Exception:
        finish(traceback.format_exc())


assert level.load_level("/Game/CityPark/Maps/LV_Khu_GEng")
handle = unreal.register_slate_post_tick_callback(tick)
level.editor_request_begin_play()

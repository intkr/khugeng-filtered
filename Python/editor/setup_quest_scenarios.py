"""Populate empty scenario arrays from existing NPC quest objective links.

Run inside Unreal's Python editor/commandlet. Dry-run is the default.
Set KHUGENG_APPLY_SCENARIOS=1 to save changes. Back up the map and close any
other editor using it before applying. Existing steps retain their targets,
conditions and routes; only missing IDs and instructions are filled.
"""

import json
import os
from pathlib import Path

import unreal


LEVEL = "/Game/CityPark/Maps/LV_Khu_GEng"
APPLY = os.environ.get("KHUGENG_APPLY_SCENARIOS") == "1"
REPORT_DIR = Path(unreal.Paths.project_saved_dir()) / "Automation/AutoQuestScenarios"
CONDITIONS = (
    unreal.QuestScenarioCondition.DIRECTED,
    unreal.QuestScenarioCondition.WAYFINDING,
    unreal.QuestScenarioCondition.INTENTIONAL_EXPLORATION,
)
CONDITION_IDS = ("directed", "wayfinding", "intentional_exploration")


def prop(actor, name):
    return actor.get_editor_property(name)


def describe_step(step):
    goal = prop(step, "objective")
    return {
        "scenario_id": str(prop(step, "scenario_id")),
        "objective": goal.get_path_name() if goal else None,
        "objective_id": str(prop(goal, "objective_id")) if goal else "",
        "objective_name": str(prop(goal, "objective_name")) if goal else "",
        "condition": str(prop(step, "condition")),
        "instruction": str(prop(step, "instruction")),
        "manual_completion": bool(prop(step, "manual_completion")),
        "waypoints": [a.get_path_name() if a else None for a in prop(step, "waypoints")],
    }


def instruction(condition):
    if condition == 0:
        return "가능한 직접적인 경로로 찾아가 주세요."
    if condition == 1:
        return (
            "주변의 단서를 살펴 길을 찾아가 주세요. "
            "길을 잃었다고 느끼면 Backspace를 누르고, 다시 길을 알게 되면 한 번 더 눌러 주세요."
        )
    return (
        "가는 길에 눈에 띄는 장소를 잠시 둘러본 뒤 목적지로 이동해 주세요. "
        "멈춰서 보거나 걸으며 둘러봐도 됩니다."
    )


def main():
    level_editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    # IsInPlayInEditor uses GUnrealEd, which is null in this commandlet context.
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before configuring scenarios.")
    if not level_editor.load_level(LEVEL):
        raise RuntimeError(f"Could not load {LEVEL}")
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    quests = sorted(
        [a for a in actors if isinstance(a, unreal.QuestActor)],
        key=lambda a: (str(prop(a, "quest_id")), a.get_actor_label()),
    )
    if not quests:
        raise RuntimeError("No QuestActor instances in the level.")
    npcs = [a for a in actors if isinstance(a, unreal.QuestGiverActor)]
    report = {"level": LEVEL, "apply": APPLY, "quests": [], "errors": [], "saved": False}
    prepared = []
    quest_ids = set()
    owners = {}

    for quest_index, quest in enumerate(quests):
        quest_id = str(prop(quest, "quest_id"))
        if quest_id in ("", "None") or quest_id in quest_ids:
            report["errors"].append(f"Missing/duplicate quest ID: {quest.get_actor_label()}")
        quest_ids.add(quest_id)
        givers = [a for a in npcs if prop(a, "quest_to_offer") == quest]
        existing = list(prop(quest, "scenario_steps"))
        entry = {
            "actor": quest.get_actor_label(), "quest_id": quest_id,
            "quest_name": str(prop(quest, "quest_name")),
            "npcs": [str(prop(a, "display_name")) for a in givers],
            "npc_paths": [a.get_path_name() for a in givers],
            "action": "preserve" if existing else "populate",
            "scenario_enabled": bool(prop(quest, "use_scenario_steps")),
            "steps": [],
        }
        report["quests"].append(entry)
        if existing:
            filled = False
            for i, step in enumerate(existing):
                condition = CONDITIONS.index(prop(step, "condition"))
                goal = prop(step, "objective")
                if str(prop(step, "scenario_id")) in ("", "None"):
                    goal_id = str(prop(goal, "objective_id")) if goal else "missing"
                    step.set_editor_property("scenario_id", f"{quest_id}_{i + 1:02d}_{goal_id}_{CONDITION_IDS[condition]}")
                    filled = True
                if not str(prop(step, "instruction")):
                    step.set_editor_property("instruction", instruction(condition))
                    filled = True
            if filled:
                prepared.append((quest, existing))
                entry["action"] = "fill_missing_fields"
            entry["steps"] = [describe_step(s) for s in existing]
            goals = [prop(s, "objective") for s in existing]
        else:
            goals = list(prop(quest, "objectives"))
            if not goals:
                report["errors"].append(f"No existing objective links: {quest_id}")
            if not givers:
                report["errors"].append(f"No NPC linked to quest: {quest_id}")
            steps = []
            for i, goal in enumerate(goals):
                if not isinstance(goal, unreal.QuestObjectiveActor):
                    report["errors"].append(f"Invalid objective: {quest_id}[{i}]")
                    continue
                goal_id = str(prop(goal, "objective_id"))
                name = str(prop(goal, "objective_name"))
                if goal_id in ("", "None") or not name:
                    report["errors"].append(f"Missing objective ID/name: {goal.get_actor_label()}")
                if not prop(goal, "complete_on_player_overlap"):
                    report["errors"].append(f"Overlap completion disabled: {goal_id}")
                # Rotate the starting condition across quests; preserve their objective order.
                condition = (quest_index + i) % len(CONDITIONS)
                step = unreal.QuestScenarioStep()
                step.set_editor_property("objective", goal)
                step.set_editor_property("scenario_id", f"{quest_id}_{i + 1:02d}_{goal_id}_{CONDITION_IDS[condition]}")
                step.set_editor_property("condition", CONDITIONS[condition])
                step.set_editor_property("instruction", instruction(condition))
                step.set_editor_property("waypoints", [])
                step.set_editor_property("waypoint_radius_cm", 200.0)
                step.set_editor_property("manual_completion", False)
                steps.append(step)
            prepared.append((quest, steps))
            entry["steps"] = [describe_step(s) for s in steps]
        scenario_ids = set()
        for step in entry["steps"]:
            sid = step["scenario_id"]
            if sid in ("", "None") or sid in scenario_ids:
                report["errors"].append(f"Missing/duplicate scenario ID: {quest_id}/{sid}")
            scenario_ids.add(sid)
            if not step["objective"]:
                report["errors"].append(f"Missing scenario objective: {quest_id}/{sid}")
            if any(a is None for a in step["waypoints"]):
                report["errors"].append(f"Missing scenario waypoint: {quest_id}/{sid}")
        for goal in goals:
            if not goal:
                continue
            path = goal.get_path_name()
            if path in owners and owners[path] != quest_id:
                report["errors"].append(f"Objective shared between quests: {path}")
            owners[path] = quest_id

    REPORT_DIR.mkdir(parents=True, exist_ok=True)
    report_path = REPORT_DIR / ("applied.json" if APPLY else "preview.json")
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    if report["errors"]:
        raise RuntimeError("Preflight failed; no changes saved. " + "; ".join(report["errors"]))
    if APPLY and prepared:
        with unreal.ScopedEditorTransaction("Populate NPC quest scenarios"):
            for quest, steps in prepared:
                quest.modify()
                quest.set_editor_property("scenario_steps", steps)
                quest.set_editor_property("use_scenario_steps", True)
                quest.set_editor_property("use_random_objectives", False)
                quest.set_editor_property("auto_start", False)
                assert len(prop(quest, "scenario_steps")) == len(steps)
        if not level_editor.save_current_level():
            raise RuntimeError("Saving configured level failed.")
        report["saved"] = True
        for entry, quest in zip(report["quests"], quests):
            entry["scenario_enabled"] = bool(prop(quest, "use_scenario_steps"))
            entry["steps"] = [describe_step(s) for s in prop(quest, "scenario_steps")]
        report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    unreal.log(f"AUTO_QUEST_SCENARIOS_COMPLETE: {len(quests)} quests; {len(prepared)} quests to update; saved={report['saved']}")


main()

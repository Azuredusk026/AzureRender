"""Advance a disposable Player profile through ordinary native save callbacks."""

import json
from datetime import date
from pathlib import Path
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.test_mainline_timer_player import save_report, slot, wait_for_slot
from test_notes_player import playing


def bridge_phase(player, formal, bridge, resources, profile, chapters, through_group, tag, output):
    output.mkdir()
    history = slot(profile, "room-unlocks")[1]
    ledger_before = slot(profile, "work-calendar")
    ordered = [chapter["group"] for chapter in chapters]
    assert ordered[:len(history)] == history and ledger_before[3] == 0
    through = ordered.index(through_group) + 1
    assert through >= len(history) and through < len(chapters)
    blocked_commands = {"Selection", "TutorialSelection", "StartTextLoop", "ReadNextForScript"}
    approved = chapters[len(history):through]
    assert not any(row["command"] in blocked_commands for chapter in approved for row in chapter["commands"])
    receipt = "mainline-bridge-" + tag
    assert slot(profile, receipt) is None
    initial_date = date.today().strftime("%Y%m%d")
    plan = {"fromIndex": len(history), "throughIndex": through, "fromLevel": ledger_before[2][0],
            "earnNext": True, "firstDate": initial_date, "receipt": receipt}
    patch = Path(__file__).resolve().with_name("mainline_native_bridge.lua").read_bytes()
    script = formal.parent / "assets/pomodoro.lua"
    normal_receipt = json.loads((formal.parent / "opening-story-room-receipt.json").read_bytes())
    assert digest(script) == normal_receipt["scriptSHA256"]
    target = bridge.parent / "assets/pomodoro.lua"
    assert target.stat().st_nlink == 1 and target.resolve() != script.resolve()
    bridge_entry = ("\nlocal mainlineBridgePlan = " + lua_value(plan) + "\n").encode("utf-8") + patch
    target.write_bytes(script.read_bytes() + bridge_entry)
    started = time.monotonic()
    with playing(player, bridge, resources, profile, output / "player",
                 player_args=("--fixed-frame-step", "--capture-fps", "4", "--set", "runtime.maxFrameRate=60")):
        report = wait_for_slot(profile, receipt, lambda row: row[1] == ordered[:through], 85)
    version, groups, ledger, trace, last_day = report
    assert version == 1 and groups == ordered[:through]
    assert slot(profile, "room-unlocks")[1] == groups and slot(profile, "work-calendar") == ledger
    assert ledger[2][0] == chapters[through]["unlockLevel"] and ledger[3] == 0
    cases = []
    for row, chapter in zip(trace, [*approved, chapters[through]], strict=True):
        group, completed, seconds, work_day, level, experience, wallet, points_delta, voices = row
        assert group == chapter["group"] and level >= chapter["unlockLevel"]
        assert completed == (group != chapters[through]["group"])
        expected = [r["row"] for r in chapter["commands"] if r.get("audioGuid")] if completed else []
        assert voices == expected, (group, voices)
        cases.append(dict(group=group, completed=completed, earnedGameSeconds=seconds, localWorkDate=work_day,
                          level=level, experience=experience, points=wallet, pointsDelta=points_delta, voiceRows=voices))
    save_report(output / "verification.json", {
        "before": ledger_before, "after": ledger, "groups": groups, "phases": cases,
        "lastSimulatedDate": last_day, "wallSeconds": time.monotonic() - started,
        "productionStorySHA256": normal_receipt["scriptSHA256"], "bridgeScriptSHA256": digest(target),
    })

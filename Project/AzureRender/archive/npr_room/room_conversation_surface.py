"""Stage the room's choice and subtitle presentation around the existing conversation state."""
import argparse
import hashlib
import json
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts


STYLE = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/conversation-surface.rcss"
OPTION_ACTIONS = {f"room-choice-option-{index}" for index in range(1, 4)}
PANEL = '<div id="room-choice-options" style="display: none;">'
BATCH_CHOOSER = b"new_work_choice(function(limit) return limit and math.min(limit, 7) or 0 end, translate)"
PRODUCTION_CHOICE = b"new_work_choice(nil, translate)"


def restore_batch_controller(program, evidence):
    wanted = evidence["productionControllerSHA256"]
    actual = hashlib.sha256(program).hexdigest()
    if actual == wanted:
        return program
    case, = evidence["observed"]
    if (case["group"] != "pomodoroend_07" or actual != case["testControllerSHA256"]
            or program.count(BATCH_CHOOSER) != 1):
        raise ValueError("The work-choice controller does not belong to the verified batch")
    restored = program.replace(BATCH_CHOOSER, PRODUCTION_CHOICE)
    if hashlib.sha256(restored).hexdigest() != wanted:
        raise ValueError("The restored work-choice controller differs from production")
    return restored


def stage(room, output, baseline=None):
    with room_copy(room, output) as project:
        config = json.loads((project / "project.azureproject").read_bytes())
        actions = config["runtime"]["input"]
        if not OPTION_ACTIONS <= actions.keys() or "room-voice-talk" not in actions:
            raise ValueError("The room must provide the existing three-option conversation input")
        doc = project / "assets/timer.rml"
        controller = project / "assets/pomodoro.lua"
        before, controller_before = digest(doc), digest(controller)
        if baseline is not None:
            evidence = json.loads(baseline.read_bytes())
            controller.write_bytes(restore_batch_controller(controller.read_bytes(), evidence))

        markup = replace_once(doc.read_text(encoding="utf-8"), PANEL,
                              '<div id="room-choice-options" role="group" aria-labelledby="room-choice-question" style="display: none;">')
        for name in ("room-choice-caption", "room-voice-caption"):
            marker = f'<div id="{name}" style="display: none;">'
            markup = replace_once(markup, marker, f'<div id="{name}" role="status" style="display: none;">')
        doc.write_text(replace_once(markup, "</style>", STYLE.read_text(encoding="utf-8") + "\n</style>"),
                       encoding="utf-8", newline="\n")
        after, controller_after = digest(doc), digest(controller)
        update_ui_receipts(project, documentSHA256=(before, after), scriptSHA256=(controller_before, controller_after))
        write(project / "conversation-ui-receipt.json", {
            "schemaVersion": 1, "inputDocumentSHA256": before, "documentSHA256": after,
            "scriptSHA256": controller_after, "inputScriptSHA256": controller_before,
            "batchEvidenceSHA256": digest(baseline) if baseline else None,
            "optionActions": sorted(OPTION_ACTIONS),
        })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--baseline", type=Path)
    stage(**vars(parser.parse_args()))

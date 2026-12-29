"""Attach the localized talk affordance to the existing room voice action."""
import argparse
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.story_chapters import lua_value


TALK_LABELS = ["話す", "Talk", "交谈", "交談", "Conversar", "대화", "Беседа"]
TALK_BUTTON = (
    '<button id="room-voice-talk" data-action="room-voice-talk" aria-labelledby="room-talk-label">'
    '<span class="room-talk-bubble" aria-hidden="true">...</span>'
    '<span id="room-talk-label">Talk</span></button>'
)
TALK_STYLE = """
#room-voice-talk {
    left: 16dp; right: auto; width: 15vh; height: 5.8vh; padding: 0; border: 1px #89ab9c; border-radius: .55vh;
    color: #e2f8eb; background-color: #193731; text-align: left;
    font-family: "Room UI Fallback"; font-size: 1.9vh;
}
#room-voice-talk:hover, #room-voice-talk:focus { background-color: #32584b; }
#room-voice-talk:active { background-color: #487160; }
.room-talk-bubble {
    position: absolute; left: .9vh; top: 1.55vh; width: 2.8vh; height: 2.5vh;
    border: 1px #89ab9c; border-radius: .4vh; color: #e2f8eb; text-align: center;
    font-family: LatoLatin; line-height: 1.45vh; pointer-events: none;
}
#room-talk-label {
    position: absolute; left: 4.75vh; top: 1.9vh; right: .65vh;
    white-space: nowrap; pointer-events: none;
}
"""


def stage(room, output):
    with room_copy(room, output) as project:
        document = project / "assets/timer.rml"
        script = project / "assets/pomodoro.lua"
        before, before_script = digest(document), digest(script)
        markup = replace_once(document.read_text(encoding="utf-8"),
                              '<button id="room-voice-talk" data-action="room-voice-talk">Talk</button>', TALK_BUTTON)
        document.write_text(replace_once(markup, "</style>", TALK_STYLE + "</style>"),
                            encoding="utf-8", newline="\n")
        line = '        host:ui_text("room-language-toggle", label("language"))'
        localized = f'        host:ui_text("room-talk-label", language:text({lua_value(TALK_LABELS)}))'
        script.write_text(replace_once(script.read_text(encoding="utf-8"), line, line + "\n" + localized),
                          encoding="utf-8", newline="\n")
        after, after_script = digest(document), digest(script)
        update_ui_receipts(project, documentSHA256=(before, after), scriptSHA256=(before_script, after_script))
        write(project / "talk-button-receipt.json", {
            "schemaVersion": 1, "documentSHA256": after, "scriptSHA256": after_script,
            "inputDocumentSHA256": before, "action": "room-voice-talk",
        })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    stage(**vars(parser.parse_args()))

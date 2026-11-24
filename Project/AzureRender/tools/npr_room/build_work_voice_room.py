"""Add timer-phase click dialogue to a previously assembled private room."""
import argparse
import json
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.build_voice_room import REST_CUE_TYPES, REST_TYPES, WORK_TYPES, phase_config, phase_responses
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.room_language import FIELDS


def attach_break_actions(program, room, pools, examples):
    motions = json.loads((room / "timer-motion-receipt.json").read_bytes())["motions"]
    additions = {}
    for lines in pools.values():
        for row in lines:
            if "animationCue" not in row:
                continue
            identity, cue = str(row["bodyMotion"]), str(row["animationCue"])
            motion = motions.get(identity)
            if not motion or cue not in motion["cues"]:
                raise ValueError(f"Missing baked motion or cue for {row['group']}")
            times = ", ".join(f"[{key}] = {seconds}" for key, seconds in motion["cues"].items())
            additions[identity] = (f'timer_voice_program.motions[{identity}] = {{state = "{motion["state"]}", '
                                   f'seconds = {motion["seconds"]}, cues = {{{times}}}}}')
    action = (examples / "timer-voice-action.lua").read_text(encoding="utf-8")
    if "local timer_voice_program = {" not in program:
        raise ValueError("Break actions require an assembled timer voice program")
    replacement = "\n".join(additions.values()) + "\n" + action.rstrip()
    program, count = re.subn(r"^function new_timer_voice_action\([^\n]*\).*?^end$", lambda _: replacement,
                             program, flags=re.MULTILINE | re.DOTALL)
    if count != 1:
        raise ValueError("Expected one timer voice controller")
    call = 'new_room_voice(translate, function(line) return timerVoice:playLine(line, "idle") end)'
    if call not in program:
        previous = "roomVoice = new_room_voice(translate)"
        if program.count(previous) != 1:
            raise ValueError("Expected the normal room voice initialization")
        program = program.replace(previous, "roomVoice = " + call)
    return program


def stage(room, output, source, inventory, audio_catalog, audio_probe, phase="work"):
    room = room.resolve(strict=True)
    if output.resolve().is_relative_to(room) or output.exists():
        raise ValueError("Expected a fresh output directory outside the input room")
    receipt = json.loads((room / "voice-receipt.json").read_bytes())
    bank, types = ("work", WORK_TYPES) if phase == "work" else ("rest", REST_TYPES)
    key = bank + "Responses"
    extended = phase == "break-cues"
    previous = receipt.get(key, {})
    if extended:
        if set(previous) != set(REST_TYPES):
            raise ValueError("Expected the ordinary break response bank before adding its cue-based periods")
        types = REST_CUE_TYPES
    if receipt["storySHA256"] != digest(inventory) or (previous and not extended):
        raise ValueError(f"Expected a matching room without the {phase} reaction bank")
    pools, media = phase_responses(json.loads(inventory.read_bytes()), json.loads(audio_catalog.read_bytes())["slots"],
                                     json.loads(audio_probe.read_bytes())["files"], types)
    language = receipt["language"]
    language_path = room / "language-receipt.json"
    if language_path.is_file():
        if json.loads(language_path.read_bytes())["storySHA256"] != receipt["storySHA256"]:
            raise ValueError("Expected the room language and voice inventory to match")
        language = FIELDS
    program = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    examples = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    if extended:
        program = attach_break_actions(program, room, pools, examples)
        pools = {**previous, **pools}
        program, count = re.subn(r"^local rest_responses = \{\n.*?^\}\n", "", program,
                                 flags=re.MULTILINE | re.DOTALL)
        if count != 1:
            raise ValueError("Expected one ordinary break bank declaration")
    code = (examples / "room-voice.lua").read_text(encoding="utf-8")
    replacement = phase_config(bank + "_responses", pools, language) + code.rstrip()
    program, count = re.subn(r"^function new_room_voice\([^\n]*\).*?^end$", lambda _: replacement, program,
                             flags=re.MULTILINE | re.DOTALL)
    if count != 1:
        raise ValueError("Expected one existing room voice controller")
    call = r'(speaking = roomVoice\(dt, phase == "idle", choiceSpeaking or timerVoiceActive,\s*languageChanged)(?:, phase == "work")?(?:, phase == "break")?\)'
    program, count = re.subn(call, r'\1, phase == "work", phase == "break")', program)
    if count != 1:
        raise ValueError("Expected the timer's room voice update")
    with tempfile.TemporaryDirectory(prefix="working-click-", dir=output.parent) as holder:
        project = Path(holder) / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        shutil.copyfile(room / "project.azureproject", project / "project.azureproject")
        for path in room.glob("*-receipt.json"):
            shutil.copyfile(path, project / path.name)
        missing = []
        for clip in media:
            path = assets / clip["asset"]
            if not path.exists():
                missing.append(clip)
            elif digest(path) != clip["sha256"] or json.loads(path.with_suffix(".ogg.azmeta").read_bytes())["id"] != clip["uuid"]:
                raise ValueError(f"Existing work voice differs: {clip['guid']}")
        stage_live_audio_media(source, missing, assets)
        (assets / "pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")
        receipt[key] = pools
        receipt["media"] = list({r["guid"]: r for r in [*receipt["media"], *media]}.values())
        write(project / "voice-receipt.json", receipt)
        publish_directory(project, output)
    return {band: len(rows) for band, rows in pools.items()}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output", "source", "inventory", "audio-catalog", "audio-probe"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--phase", choices=("work", "break", "break-cues"), default="work")
    print(json.dumps(stage(**vars(cli.parse_args()))))

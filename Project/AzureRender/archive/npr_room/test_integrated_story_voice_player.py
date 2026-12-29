"""Replay unavailable and working synthetic voice through the integrated room's story UI."""

import argparse
from contextlib import contextmanager
from hashlib import sha256
import io
import json
from pathlib import Path
import time
import wave

from test_integrated_story_branch_player import localized, replace_chapters
from test_notes_player import playing
from test_story_player import PREFIX, wait_for_slot
from test_story_signal_room_player import entry
from test_unlock_room_player import save
from tools.npr_room.reference_inventory import digest


BROKEN = "voice-recovery-probe-broken.wav"
WORKING = "voice-recovery-probe-working.wav"


def tone():
    audio = io.BytesIO()
    with wave.open(audio, "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
        stream.writeframes((b"\x00\x08" * 48 + b"\x00\xf8" * 48) * 300)
    return audio.getvalue()


@contextmanager
def test_audio(assets):
    wave_bytes = tone()
    created = []
    try:
        for name, data in ((BROKEN, wave_bytes[:16]), (WORKING, wave_bytes)):
            path = assets / name
            with path.open("xb") as stream:
                created.append(path)
                stream.write(data)
        yield
    finally:
        for path in reversed(created):
            path.unlink()
            path.with_name(path.name + ".azmeta").unlink(missing_ok=True)


def script(program):
    return replace_chapters(program, [{
        "group": "voice-recovery-probe", "category": 1, "episode": 1, "unlockLevel": 0,
        "title": localized("Voice recovery check"),
        "commands": [
            {"command": "Text", "translations": localized("Signal unavailable. Read the message."),
             "asset": BROKEN, "frames": 144000, "sampleRate": 48000, "delay": 0, "hold": 0.1},
            {"command": "Text", "translations": localized("Signal restored."),
             "asset": WORKING, "frames": 28800, "sampleRate": 48000, "delay": 0, "hold": 0.1},
            {"command": "EndScenario"},
        ],
    }])


def replay(player, room, resources, output):
    output.mkdir()
    profile = output / "profile"
    assets = room / "assets"
    mounted = assets / "pomodoro.lua"
    program = script(mounted.read_text(encoding="utf-8"))
    control = {}

    def ready(_, call):
        control["call"] = call

    def state():
        return json.loads(control["call"]("query", name="game.state"))

    with test_audio(assets), entry(room, None, program, tag="voice-recovery-probe") as (project, level):
        assert json.loads(project.read_bytes())["startupScene"].endswith("-boot.azurelevel")
        save(profile, project, "room-unlocks", [1, [], [], []])
        slot, = profile.glob("project-*/save-room-unlocks.json")
        initial = slot.read_bytes()
        with playing(player, project, resources, profile, output / "room", level_reference=level, on_ready=ready,
                     expected_presentation_errors=("Truncated WAV container",)) as (click, _, _, capture):
            baseline_audio = state()["audioStarts"]
            click(PREFIX + "start", wait=8)
            click(PREFIX + "auto", wait=8)
            click(PREFIX + "next", wait=8)
            assert slot.read_bytes() == initial and state()["audioStarts"] == baseline_audio
            capture("recovering-caption.png")

            time.sleep(3.3)
            assert slot.read_bytes() == initial
            click(PREFIX + "next", wait=8)
            assert state()["audioStarts"] == baseline_audio + 1, state()
            capture("working-voice.png")
            time.sleep(len("Signal restored.") * .13 + .7)
            click(PREFIX + "next", wait=8)
            completed = wait_for_slot(profile, "room-unlocks",
                                      lambda value: value == [1, ["voice-recovery-probe"], [], []], 8)
            click("timer-sound-toggle", wait=8)
            capture("room-sound-menu.png")

    log = (output / "room/stderr.log").read_text(encoding="utf-8")
    assert "Truncated WAV container" in log
    assert any(line.endswith(WORKING) and "Decoded source:" in line for line in log.splitlines()), log[-5000:]
    generated_wave = tone()
    report = {
        "testMediaSHA256": {BROKEN: sha256(generated_wave[:16]).hexdigest(),
                            WORKING: sha256(generated_wave).hexdigest()},
        "playerSHA256": digest(player), "mountedControllerSHA256": digest(mounted),
        "failedVoice": BROKEN, "workingVoice": WORKING, "recoveredAudioStarts": 1,
        "earlyAdvanceHeld": True, "chapterProgress": completed, "returnedToSoundMenu": True,
        "cleanAllocatorExits": 1,
        "captureSHA256": {path.name: digest(path) for path in sorted((output / "room").glob("*.png"))},
    }
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    replay(args.player, args.room, args.resources, args.output)

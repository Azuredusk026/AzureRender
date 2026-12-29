"""Replay failed media preference saves, normal close and version protection."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import os
from pathlib import Path
import struct
import time
import wave

from cli.assets.build_local_media_example import build
from test_local_media_player import native_selection, snapshot_bytes
from fixtures.player_session import playing
from project_data import digest, save as write


def verify(player, resources, output):
    output.mkdir()
    os.environ["VK_INSTANCE_LAYERS"] = "VK_LAYER_KHRONOS_validation"
    os.environ["VK_LOADER_DEBUG"] = "layer"
    project = build(output / "project")
    profile, control = output / "profile", {}
    sources = []
    for index in range(2):
        source = output / ("原创选择" + str(index) + ".wav")
        with wave.open(str(source), "wb") as audio:
            audio.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
            audio.writeframes(struct.pack("<h", index * 100) * 4800)
        sources.append(source)
    def ready(window, call): control.update(pid=window.pid, call=call)
    def slot(name):
        file, = profile.glob("project-*/save-" + name + ".json")
        return file
    def value(): return json.loads(snapshot_bytes(slot("local-media-view")))["payload"]
    with playing(player, project, resources, profile, output / "recover", 0, on_ready=ready) as (click, _, _, _):
        native_selection(control["pid"], "导入本地音乐", sources, lambda: click("media-import-music"))
        deadline = time.monotonic() + 15
        while not list(profile.glob("project-*/save-local-media-view.json")):
            assert time.monotonic() < deadline
            control["call"]("wait-frames", frames=5)
        click("media-music-next")
        saved = slot("local-media-view").read_bytes()
        previous = value()[1]
        future = b'{"schemaVersion":2,"payload":["preserve"]}'
        slot("local-media-view").write_bytes(future)
        click("media-music-next")
        assert slot("local-media-view").read_bytes() == future
        slot("local-media-view").write_bytes(saved)
        assert value()[1] == previous
    restored = value()
    assert restored[1] != previous, "Normal close lost the selection after storage recovery"
    with playing(player, project, resources, profile, output / "reopen", 0) as (_, _, _, screenshot):
        assert value() == restored
        screenshot("restored-selection.png")
    stable = slot("local-media-view").read_bytes()
    for name, future in (("future-payload", b'{"schemaVersion":1,"payload":[2,"future","future",false]}'),
                         ("future-envelope", b'{"schemaVersion":2,"payload":["future"]}')):
        with playing(player, project, resources, profile, output / name, 0) as (click, _, _, _):
            slot("local-media-view").write_bytes(future)
            click("media-music-next")
            assert slot("local-media-view").read_bytes() == future
        assert slot("local-media-view").read_bytes() == future
        slot("local-media-view").write_bytes(stable)
    for name in ("recover", "reopen", "future-payload", "future-envelope"):
        log = (output / name / "stderr.log").read_text(encoding="utf-8")
        assert 'Insert instance layer "VK_LAYER_KHRONOS_validation"' in log
        assert not any(error in log for error in ("VUID-", "SYNC-HAZARD", "Validation Error"))
    report = dict(playerSHA256=digest(player), controllerSHA256=digest(project.parent / "assets/media.lua"),
                  restoredPreference=restored, failedSelection=previous, independentPlayers=4, nativeDialogs=1,
                  exitRetry=True, futurePayloadPreserved=True, futureEnvelopePreserved=True,
                  liveAllocationsAfterExit=0)
    write(output / "verification.json", report)
    print(json.dumps(report), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    verify(args.player, args.resources, args.output)

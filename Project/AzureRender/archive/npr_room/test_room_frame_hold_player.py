"""Verify scene frame retention and release through the Room Player."""

import argparse
import json
from pathlib import Path
import shutil
import sys

from PIL import Image, ImageChops

from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, query_state, write_json
from test_notes_player import playing
from test_room_window_player import physical_client_pixels
from test_story_player import slot, wait_for_slot


KEYS = {"hold-begin": 49, "hold-cancel": 50, "hold-probe": 51, "hold-next-scene": 52}
PROBE = """
local frame, camera, presentation
function init()
    frame = 0
    camera = assert(self:find("room-camera"))
    presentation = assert(new_story_frame_hold(self))
    presentation:begin()
end
function update(dt)
    frame = frame + 1
    camera:set("azure.transform", "rotation", {0, -90 + 5 * math.sin(frame / 8), 0})
    if self:pressed("hold-begin") then
        presentation:effect({command = "CameraStop_1", holdSeconds = -1}, 0)
    elseif self:pressed("hold-cancel") then
        presentation:finish()
    elseif self:pressed("hold-next-scene") then
        self:load_level("assets:/hold-second.azurelevel")
    end
    presentation:update(dt)
    if self:pressed("hold-probe") then
        assert(self:try_write_save("frame-hold-probe", {frame}))
    end
end
"""


def stage(room, output):
    with room_copy(room, output) as project:
        assets = project / "assets"
        descriptor = project / "project.azureproject"
        config = json.loads(descriptor.read_bytes())
        inputs = config["runtime"]["input"]
        assert not any(set(KEYS.values()).intersection(keys) for keys in inputs.values())
        inputs.update({action: [key] for action, key in KEYS.items()})
        write_json(descriptor, config)
        document = assets / "timer.rml"
        marker = '<div style="position:absolute; left:0; top:0; width:30px; height:30px; ' \
                 'z-index:100; background-color:#ff00ff;"></div>'
        document.write_text(document.read_text(encoding="utf-8").replace("</body>", marker + "</body>"),
                            encoding="utf-8")
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        level["nodes"].extend((
            {"id": "opening-story-frame-hold", "components": {"azure.screen-frame-hold": {
                "type": "azure.screen-frame-hold", "version": 1, "data": {},
            }}},
            {"id": "frame-hold-probe", "components": {"azure.script": {
                "type": "azure.script", "version": 2, "data": {"asset": "assets:/hold-probe.lua",
                    "librarySet": "assets:/hold-probe.azlualibs"},
            }}},
        ))
        write_json(level_path, level)
        level["id"] = "hold-second"
        write_json(assets / "hold-second.azurelevel", level)
        (assets / "hold-probe.lua").write_text(PROBE, encoding="utf-8")
        write_json(assets / "hold-probe.azlualibs", {"schemaVersion": 1,
                   "libraries": ["assets:/story-frame-hold.lua"]})
    return output / "project.azureproject"


def changed(first, second):
    with Image.open(first) as left, Image.open(second) as right:
        return ImageChops.difference(left.convert("RGB"), right.convert("RGB")).getbbox() is not None


def has_live_overlay(path):
    with Image.open(path) as image:
        r, g, b = image.convert("RGB").getpixel((12, 12))
        return r > 220 and g < 50 and b > 220


def replay(player, room, resources, warm_cache, output):
    output.mkdir()
    entry = stage(room, output / "room")
    cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache)
    profile = output / "profile"
    launch = output / "player"
    control = {}

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        control.update(window=window, call=call)
        call("input", domain="game", event={"action": "focus", "focused": True})

    with physical_client_pixels(), playing(player, entry, resources, profile, launch,
                                            on_ready=ready) as (_, press, _, capture):
        call = control["call"]
        old_target = query_state(call)["levelReference"]

        def key(action):
            press(KEYS[action], "game")
            call("wait-frames", frames=5)

        def script_frame():
            previous = slot(profile, "frame-hold-probe")
            key("hold-probe")
            return wait_for_slot(profile, "frame-hold-probe", lambda value: value != previous, 8)[0]

        def assert_retained(label):
            before = script_frame()
            first = capture(f"{label}-first.png")
            call("wait-frames", frames=18)
            second = capture(f"{label}-second.png")
            after = script_frame()
            assert after > before and not changed(first, second), (label, before, after)
            assert not has_live_overlay(first) and not has_live_overlay(second), label
            return after - before

        key("hold-begin")
        advancing = [assert_retained("first-scene")]
        key("hold-cancel")
        live_first = capture("released-first.png")
        assert has_live_overlay(live_first)
        call("wait-frames", frames=22)
        assert changed(live_first, capture("released-second.png"))

        key("hold-begin")
        assert control["window"].resize(1100, 700)
        for _ in range(30):
            call("wait-frames", frames=4)
            extent = json.loads(call("query", name="render.sampling"))["outputExtent"]
            if extent == [1100, 700]:
                break
        assert extent == [1100, 700], extent
        advancing.append(assert_retained("new-extent"))

        key("hold-next-scene")
        for _ in range(55):
            scene = query_state(call)
            if scene["levelReference"] == "assets:/hold-second.azurelevel" and not scene["loading"]:
                break
            call("wait-frames", frames=12)
        assert scene["levelReference"] == "assets:/hold-second.azurelevel" and not scene["loading"], scene
        after_switch = capture("new-scene-first.png")
        call("wait-frames", frames=25)
        assert changed(after_switch, capture("new-scene-second.png"))
        key("hold-begin")
        advancing.append(assert_retained("second-scene"))

    log = (launch / "stderr.log").read_text(encoding="utf-8")
    assert "VK_LAYER_KHRONOS_validation" in log
    assert "VUID-" not in log and "SYNC-HAZARD" not in log, log[-4000:]
    result = {"playerSHA256": digest(player), "sceneReferences": [old_target, scene["levelReference"]],
              "resizedOutput": extent, "heldImagePairsEqual": 3, "scriptAdvancedFrames": advancing,
              "cancellationResumedLiveView": True, "sceneSwitchResumedLiveView": True,
              "liveOverlayHiddenWhileHeld": True, "cleanExits": 1}
    write_json(output / "verification.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    keys = ("player", "room", "resources", "warm-cache", "output")
    for key in keys:
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    replay(*(getattr(args, key.replace("-", "_")).resolve() for key in keys))

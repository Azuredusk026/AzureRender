"""Replay synchronized direction instability in two Player scenes."""

import argparse
import json
from pathlib import Path
import shutil
import sys
import time

from PIL import Image

from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, query_state, write_json
from test_notes_player import playing
from test_story_player import slot, wait_for_slot


KEYS = {"unstable-start": 49, "unstable-cancel": 50, "unstable-probe": 51, "unstable-switch": 52}
SECOND = "assets:/unstable-second.azurelevel"
NODES = {f"opening-story-{name}": f"azure.screen-{kind}" for name, kind in
         (("glitch", "glitch"), ("screen-move", "move"), ("blackout", "blackout"),
          ("noise", "noise"), ("chromatic", "chromatic"))}
PROBE = """
local frame, effects, noise
local kinds = {
    {"opening-story-glitch", "azure.screen-glitch"},
    {"opening-story-screen-move", "azure.screen-move"},
    {"opening-story-blackout", "azure.screen-blackout"},
    {"opening-story-noise", "azure.screen-noise"},
    {"opening-story-chromatic", "azure.screen-chromatic"},
}
function init()
    effects = new_story_unstable(self)
    effects:begin({category = 1, commands = {}}, false)
    noise = assert(self:find("opening-story-noise"))
    frame = 0
end
function update(dt)
    frame = frame + 1
    if self:pressed("unstable-start") then
        noise:set("azure.screen-noise", "opacity", 1)
        effects:effect({command = "DirectionAdjustAllUnstable", arguments = {"1", "1.6", "isSine"}}, .45)
    elseif self:pressed("unstable-cancel") then
        effects:finish()
        noise:set("azure.screen-noise", "opacity", 0)
    elseif self:pressed("unstable-switch") then
        self:load_level("assets:/unstable-second.azurelevel")
    end
    effects:update(dt)
    if self:pressed("unstable-probe") then
        local record = {frame}
        for _, spec in ipairs(kinds) do
            record[#record + 1] = assert(self:find(spec[1])):get(spec[2], "unstable")
        end
        assert(self:try_write_save("unstable-probe", record))
    end
end
"""


def stage(room, output):
    with room_copy(room, output) as project:
        assets = project / "assets"
        descriptor = project / "project.azureproject"
        data = json.loads(descriptor.read_bytes())
        inputs = data["runtime"]["input"]
        assert not any(set(KEYS.values()).intersection(keys) for keys in inputs.values())
        inputs.update({action: [key] for action, key in KEYS.items()})
        write_json(descriptor, data)
        path = assets / "room.azurelevel"
        level = json.loads(path.read_bytes())
        for name, kind in NODES.items():
            values = {"instabilityTimeline": "assets:/test-noise-timeline.png"} if kind == "azure.screen-noise" else {}
            level["nodes"].append({"id": name, "components": {
                kind: {"type": kind, "version": 1, "data": values},
            }})
        level["nodes"].append({"id": "room-instability-probe", "components": {"azure.script": {
            "type": "azure.script", "version": 2,
            "data": {"asset": "assets:/unstable-probe.lua", "librarySet": "assets:/unstable-probe.azlualibs"},
        }}})
        write_json(path, level)
        level["id"] = "unstable-second"
        write_json(assets / "unstable-second.azurelevel", level)
        (assets / "unstable-probe.lua").write_text(PROBE, encoding="utf-8")
        write_json(assets / "unstable-probe.azlualibs", {"schemaVersion": 1, "libraries": ["assets:/story-noise.lua"]})
        Image.new("RGBA", (64, 1), (255, 255, 255, 255)).save(assets / "test-noise-timeline.png")
    return output / "project.azureproject"


def monochrome_fraction(path):
    with Image.open(path) as image:
        width, height = image.size
        cropped = image.crop((width // 4, height // 4, width * 3 // 4, height // 2)).convert("RGB")
        data = cropped.tobytes()
        count = sum(data[i] == data[i + 1] == data[i + 2] and data[i] in (0, 255)
                    for i in range(0, len(data), 3))
        return count / (cropped.width * cropped.height)


def replay(player, room, resources, warm_cache, output):
    output.mkdir()
    entry = stage(room, output / "room")
    cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache)
    profile = output / "profile"
    controls = {}

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        controls["call"] = call
        call("input", domain="game", event={"action": "focus", "focused": True})

    def observe(press):
        previous = slot(profile, "unstable-probe")
        press(KEYS["unstable-probe"], "game")
        row = wait_for_slot(profile, "unstable-probe", lambda item: previous is None or item[0] != previous[0], 5)
        values = row[1:]
        assert len(values) == 5 and max(values) - min(values) < 1e-6, values
        return values

    options = ("--fixed-frame-step", "--capture-fps", "60", "--set", "runtime.maxFrameRate=60")
    with playing(player, entry, resources, profile, output / "player", on_ready=ready,
                 player_args=options) as (_, press, _, capture):
        call = controls["call"]
        press(KEYS["unstable-start"], "game")
        assert observe(press) == [0] * 5
        noisy = monochrome_fraction(capture("before-tween.png"))
        call("wait-frames", frames=55)
        intermediate = observe(press)
        assert 0 < intermediate[0] < 1, intermediate
        for _ in range(3):
            call("wait-frames", frames=40)
        assert observe(press) == [1] * 5
        attenuated = monochrome_fraction(capture("after-tween.png"))
        assert noisy > .85 and attenuated < noisy * .6, (noisy, attenuated)
        press(KEYS["unstable-cancel"], "game")
        assert observe(press) == [0] * 5

        press(KEYS["unstable-start"], "game")
        call("wait-frames", frames=48)
        assert observe(press)[0] > 0
        press(KEYS["unstable-switch"], "game")
        deadline = time.monotonic() + 10
        while query_state(call)["levelReference"] != SECOND:
            assert time.monotonic() < deadline, "Second scene did not become ready"
            time.sleep(.05)
        assert observe(press) == [0] * 5

        press(KEYS["unstable-start"], "game")
        call("wait-frames", frames=58)
        after_switch = observe(press)
        assert 0 < after_switch[0] < 1, after_switch
        press(KEYS["unstable-cancel"], "game")
        assert observe(press) == [0] * 5
    proof = {"playerSHA256": digest(player), "intermediateValues": intermediate,
             "intermediateValuesAfterSwitch": after_switch, "noiseFractionBefore": noisy,
             "noiseFractionAfter": attenuated, "clearAfterCancelAndSwitch": True, "cleanExits": 1}
    write_json(output / "verification.json", proof)
    return proof


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    keys = ("player", "room", "resources", "warm-cache", "output")
    for key in keys:
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(replay(*(getattr(args, key.replace("-", "_")).resolve() for key in keys))))

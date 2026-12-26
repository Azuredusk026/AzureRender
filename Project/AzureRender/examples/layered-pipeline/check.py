"""Check project references and sample the shipped director through the Player Lua ABI."""
import argparse
import base64
import json
from pathlib import Path
import runpy
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parent
ENGINE = ROOT.parents[1]


def document(path):
    return json.loads(path.read_text(encoding="utf8"))


def resolve(uri, assets):
    mount, relative = uri.split(":/", 1)
    root = {"assets": assets, "engine": ENGINE}[mount]
    path = (root / relative).resolve(strict=True)
    assert path.is_relative_to(root) and path.is_file(), uri
    return path


def inspect(entry):
    project = document(entry)
    assets = (ROOT / project["mounts"][0]["path"]).resolve()
    level = document(resolve(project["startupScene"], assets))
    components = level["nodes"][0]["components"]
    layout = resolve(components["azure.game-ui"]["data"]["asset"], assets)
    scene = document(layout)
    items = {item["id"]: item for item in scene["items"]}
    assert len(items) == len(scene["items"]) == 3
    assert items["back"]["depth"] < items["grid"]["depth"] < items["chip"]["depth"]
    assert items["grid"]["parallax"] < items["chip"]["parallax"]
    for item in (items["grid"], items["chip"]):
        for name in [item["image"], item["normal"], item["mask"], *item.get("variants", [])]:
            assert (layout.parent / name).is_file()
    panel = ElementTree.parse(layout.parent / scene["ui"])
    ids = {e.get("id") for e in panel.iter()}
    assert {"vn-auto", "vn-choice-1", "vn-choice-2", "vn-text", "vn-speaker", "vn-status"} <= ids
    actions = {e.attrib["data-action"] for e in panel.iter() if "data-action" in e.attrib}
    assert actions == project["runtime"]["input"].keys()
    script = components["azure.script"]["data"]
    libs = document(resolve(script["librarySet"], assets))
    table, = libs["tables"]
    assert table["name"] == "story"
    story = document(resolve(table["asset"], assets))["value"]
    return level, scene, story, resolve(script["asset"], assets)


def check(library):
    main, scene, story, director = inspect(ROOT / "project.azureproject")
    ref, ref_scene, ref_story, ref_director = inspect(ROOT / "reference.azureproject")
    assert main["nodes"] == ref["nodes"] and (scene, story, director) == (ref_scene, ref_story, ref_director)
    assert "renderSettings" not in main and ref["renderSettings"] == {"layeredWeather": 0, "layeredBlur": 0}

    for source, names in [("test_model.gltf", ("tile", "swap", "normal")),
                          ("texture_sharing/material-a.gltf", ("mask",))]:
        images = document(ENGINE / "assets_public" / source)["images"]
        for image, name in zip(images, names, strict=True):
            encoded = image["uri"].removeprefix("data:image/png;base64,")
            assert (ROOT / "assets" / (name + ".png")).read_bytes() == base64.b64decode(encoded, validate=True)

    helpers = runpy.run_path(str(ROOT.parent / "visual-novel/tests/check_director.py"))
    bindings = """
local key, rows, saved
local labels = {}
self = {
    pressed = function(_, k) return k == key end,
    ui_text = function(_, id, text) labels[id] = text end,
    ui_visible = function() end, ui_class = function() end,
    ui_layers = function(_, batch)
        rows = {}
        for _, row in ipairs(batch) do rows[row[1]] = row end
    end,
    try_write_save = function(_, slot, value) assert(slot == "layer-check"); saved = value; return true end,
    read_save = function(_, slot) assert(slot == "layer-check"); return saved end
}
local function tick(dt, action) key = action; update(dt); key = nil end
init()
tick(0)
assert(rows.camera[2] == 0 and rows.pose[7] == 0)
tick(0.75)
assert(rows.camera[2] == 24 and rows.pose[7] == 1)
tick(0.25)
assert(rows.camera[2] == 32 and rows.light[3] == 300 and rows.pose[7] == 0)
tick(1, "vn-next")
tick(1, "vn-choice-1")
tick(0, "vn-choice-1")
assert(labels["vn-speaker"] == "Wet")
tick(0.5)
assert(rows.rain[2] == 0.4 and rows.pose[7] == 0)
assert(rows.lensRipple[2] == 0.125 and rows.gradeGamma[2] == 0.9375 and rows.gradeGamma[4] == 1.0625)
tick(0, "vn-save")
assert(saved[4] == "rain" and saved[5] == 0.5 and saved[8][1][2] == true)
tick(0.5)
assert(rows.rain[2] == 0.8 and rows.pose[7] == 1)
tick(0, "vn-choice-1")
tick(1, "vn-next")
tick(1)
tick(0, "vn-choice-2")
assert(labels["vn-speaker"] == "Dry" and rows.rain[2] == 0)
assert(rows.lensRipple[2] == 0 and rows.gradeGamma[2] == 1)
tick(0, "vn-load")
assert(labels["vn-speaker"] == "Wet" and labels["vn-status"] == "Loaded" and rows.rain[2] == 0.4)
assert(rows.lensRipple[2] == 0.125 and rows.gradeGamma[2] == 0.9375)
shutdown()
"""
    source = "datasets={story=" + helpers["lua_literal"](story) + "}\n"
    helpers["run"](library, (source + director.read_text(encoding="utf8") + "\n" + bindings).encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    check(parser.parse_args().library)
    print("Two levels, four textures, RmlUi actions and director samples passed.")

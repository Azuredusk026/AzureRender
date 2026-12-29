"""Read-only evidence audit for the 6850 Windows room delivery. No Player launch."""

import argparse
import hashlib
from html.parser import HTMLParser
import json
from pathlib import Path
import re

from .test_pomodoro_runtime import run as run_lua


def require(condition, message):
    if not condition:
        raise ValueError(message)


def checked(path, expected):
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    require(digest == expected, f"SHA-256 mismatch: {path.name}")
    return digest


def load(path):
    return json.loads(path.read_bytes())


class Controls(HTMLParser):
    def __init__(self):
        super().__init__()
        self.bindings = {}

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        name = attributes.get("id", "")
        if not name.startswith(("display-", "settings-")) or tag not in ("button", "input"):
            return
        action = attributes.get("data-action-on-blur" if tag == "input" else "data-action")
        require(name not in self.bindings and action, f"Duplicate or unbound control: {name}")
        self.bindings[name] = action


def controls(markup, actions):
    parser = Controls()
    parser.feed(markup)
    parser.close()
    missing = set(parser.bindings.values()).difference(actions)
    require(not missing, f"Missing project actions: {sorted(missing)}")
    return parser.bindings


def reference(recovery):
    captures = recovery / "Evidence/OriginalGameCapture"
    source = recovery / "UnityProject/ExportedProject/Assets/Scripts/Assembly-CSharp/Bulbul"
    inputs = {
        captures / "original-graphics-settings.png": "4dd9a185d384c71d8692ec78834a3c25f220c3d0c4ef66c49838f27658de5087",
        captures / "capture-manifest.json": "8e712ff364da9794354ced58a067e8c8506b0c0d6c3b8e58ace893c5b6afd9da",
        source / "SettingUI.cs": "0dd54e92e17fd897ffbf5e6a88d65187e440d5b2bd7e3efde381dbd499e9ab24",
        source / "SettingService.cs": "8b3019e51eb2bf85462e4c7e39ceaac3679a9e64d4ccf28da4dc474c488d00bb",
        source / "MyDefine.cs": "2be3c3b79e2b99683a84160fc5d4921cc811f95cd2bea58a4b7ab4491fdf823b",
    }
    hashes = {path.name: checked(path, expected) for path, expected in inputs.items()}
    metadata = load(captures / "capture-manifest.json")
    require(metadata["configuredResolution"] == [1280, 720] and
            any(s["file"] == "original-graphics-settings.png" and s["capturedSize"] == [856, 511]
                for s in metadata["screenshots"]), "Unexpected reference capture")
    ui = (source / "SettingUI.cs").read_text(encoding="utf8")
    levels = re.findall(r"ChangeGraphicQuality\(GraphicQualityLevel\.(\w+)\)", ui)
    limits = [int(re.search(r"_renderScaleSlider\." + k + r"Value = (\d+)f", ui)[1]) for k in ("min", "max")]
    require(set(levels) == {"Low", "Medium", "High"} and limits == [35, 100] and
            "_renderScaleSlider.wholeNumbers = true" in ui, "Unexpected desktop reference")
    return dict(sha256=hashes, quality=levels, scalePercent=limits, qualityShown=metadata["quality"],
                renderScaleShown=metadata["renderScale"])


class Script:
    """Supply an in-memory fixture to the existing Lua test runner."""

    def __init__(self, text):
        self.text = text

    def read_bytes(self):
        return self.text.encode("utf8")

    def __str__(self):
        return "room-parity-fixture.lua"


FIXTURE = """
local state = {mode=0, resolution=3, locale=3, vsync=false, alwaysOnTop=false,
               activeFrameRate=60, inactiveFrameRate=24}
local saves, labels, fields, visible = {}, {}, {}, {}
local action, reject
local node = {
    get=function(_, component, key) assert(component=="azure.window-presentation"); return state[key] end,
    set=function(_, component, key, value) assert(component=="azure.window-presentation"); state[key]=value end
}
self = {
    find=function(_, name) assert(name=="room-display-window"); return node end,
    pressed=function(_, name) return name==action end,
    ui_focus=function() end, ui_class=function() end,
    ui_visible=function(_, key, value) visible[key]=value end,
    ui_text=function(_, key, value) labels[key]=value end,
    ui_value=function(_, key) return fields[key] end,
    ui_set_value=function(_, key, value) fields[key]=value end,
    read_save=function(_, key) return saves[key] end,
    try_write_save=function(_, key, value)
        if reject then return false end
        saves[key]=value
        return true
    end
}
local function press(id)
    action=assert(bindings[id], id)
    update()
    action=nil
end
init()
press("display-toggle")
press("settings-tab-graphics")
assert(visible["settings-graphics"] and labels["display-resolution"]=="自定义")
press("settings-rate-30")
assert(state.activeFrameRate==30 and saves["room-frame-rates"][2]==30)
press("settings-rates-reset")
assert(state.activeFrameRate==60 and state.inactiveFrameRate==24)
press("display-resolution")
assert(visible["settings-resolution-menu"])
press("settings-resolution-1")
assert(state.resolution==1 and saves["room-window-settings"][3]==1)
press("display-resolution")
press("settings-resolution-0")
assert(state.resolution==0 and saves["room-window-settings"][3]==0)
press("settings-vsync-on")
assert(state.vsync and saves["room-vsync"][2])
reject=true
press("settings-vsync-off")
assert(state.vsync and saves["room-vsync"][2])
reject=false
press("settings-vsync-off")
assert(not state.vsync and not saves["room-vsync"][2])
fields["display-frame-inactive"]="25"
press("display-frame-inactive")
assert(state.inactiveFrameRate==25 and saves["room-frame-rates"][3]==25)
press("settings-close")
assert(not visible["display-panel"])
state.resolution, state.inactiveFrameRate, state.vsync=3, 24, true
init()
assert(state.resolution==0 and state.inactiveFrameRate==25 and not state.vsync)
"""


def fixture(bindings):
    entries = []
    for control, action in bindings.items():
        require(all(re.fullmatch("[a-z0-9-]+", v) for v in (control, action)), "Unsafe binding")
        entries.append(f'["{control}"]="{action}"')
    return Script("local bindings={" + ",".join(entries) + "}\n" + FIXTURE)


def selected_rate(values):
    # Green channel on the upper and lower borders of the two preset buttons.
    require(len(values) == 2 and min(values) < 80 and max(values) > 150, "Ambiguous FPS highlight")
    return (30, 60)[values.index(max(values))]


def film_evidence(movie, evidence, spec):
    import cv2

    capture = evidence / "review/capture.json"
    checked(capture, "df73f76db383079e068f1dea9747193ef13853599256bb2622c4531cba0a6225")
    data = load(capture)
    require(all(data[k] == spec[k] for k in ("playerSHA256", "projectLockSHA256")), "Wrong capture")
    folder = evidence / "night-ui"
    checked(folder / "recording.json", data["shots"]["night-ui"]["receipt"])
    receipt = load(folder / "recording.json")
    require(all(receipt[k] == v for k, v in spec.items()), "Wrong shot identity")
    checked(folder / "actions.json", receipt["actionsSHA256"])
    actions = load(folder / "actions.json")["actions"]
    start = sum(end - begin for _, begin, end in data["segments"][:-1])
    shot, begin, end = data["segments"][-1]
    require(shot == "night-ui" and start + end - begin == 1419, "Wrong edit list")
    events = [(item["frame"] + receipt["delay"] + start - begin, item["key"])
              for item in actions if item.get("down")]
    route = ["display-toggle", "settings-rate-30", "settings-rates-reset", "display-toggle"]
    frames = [frame for frame, key in events if any(key in receipt["captureBindings"][k] for k in route)]
    require(len(frames) == 4 and all((frame, receipt["captureBindings"][key][0]) in events
                                    for frame, key in zip(frames, route)), "Wrong settings replay")
    samples = [(left + right) // 2 for left, right in zip(frames, frames[1:])]
    result = []
    video = cv2.VideoCapture(str(movie))
    try:
        require(video.get(cv2.CAP_PROP_FPS) == 24 and video.get(cv2.CAP_PROP_FRAME_COUNT) == 1419,
                "Unexpected film format")
        require(video.set(cv2.CAP_PROP_POS_FRAMES, samples[0]), "Cannot seek movie")
        for index in range(samples[0], samples[-1] + 1):
            ok, frame = video.read()
            require(ok and frame.shape == (720, 1280, 3), "Bad film frame")
            if index in samples:
                green = [round(float(frame[[385, 412], x:x + 45, 1].mean()), 2) for x in (599, 674)]
                result.append(dict(frame=index, borderGreen=green, selected=selected_rate(green)))
    finally:
        video.release()
    require([r["selected"] for r in result] == [60, 30, 60], "Preset or reset not visible")
    return result


def pipelines(recovery):
    project = recovery / "UnityProject/ExportedProject"
    quality = project / "ProjectSettings/QualitySettings.asset"
    checked(quality, "bf2abdbe50eb12897bf177da64090e624628099e089b9b547eaf52510d094517")
    profiles = [
        ("Performant", "90e1ddd1798d5c36de0de9c428d669df45fc82eb6bcb650fd4cfda5f5ca5d116"),
        ("Balanced", "3a7a4fef10ac99449654c5581873479bc5e6b3d77c8ff46a5acc510a6395322b"),
        ("HighFidelity", "166cdb7d477a51030ae9461c5de09e2ed99e9bdf5edf53a40362cd5d462371c6"),
    ]
    sections = quality.read_text(encoding="utf8").split("\n    name: ")[1:]
    require(len(sections) == 3, "Unexpected QualitySettings")
    out = {}
    for section, (name, digest) in zip(sections, profiles):
        path = project / "Assets/MonoBehaviour" / f"PC_URP-{name}.asset"
        checked(path, digest)
        guid = re.search(r"customRenderPipeline: .*guid: (\w+)", section)[1]
        meta = path.with_suffix(".asset.meta").read_text(encoding="utf8")
        require(section.splitlines()[0] == name and f"guid: {guid}" in meta.splitlines(), "Wrong URP profile")
        values = dict(re.findall(r"^  m_(\w+): (.+)$", path.read_text(encoding="utf8"), re.M))
        keys = ("MSAA", "RenderScale", "MainLightShadowsSupported", "MainLightShadowmapResolution",
                "AdditionalLightsShadowmapResolution", "ShadowCascadeCount", "ShadowDistance",
                "AdditionalLightsRenderingMode", "AdditionalLightShadowsSupported")
        out[name] = dict(guid=guid, sha256=digest, settings={key: int(values[key]) for key in keys})
    return out


def audit(recovery, installation, delivery):
    archive = installation / "rollback"
    receipt = archive / "approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    approved = load(receipt)
    index = installation / "installation.json"
    checked(index, approved["installationSHA256"])
    snapshot = load(index)
    movie = "demos/02_congyin_room_1to1.mp4"
    for key, digest in approved["files"].items():
        checked(delivery / key, digest)
    session = Path(snapshot["root"]) / "session"
    project = session / ("room-" + snapshot["project"])
    player = Path(snapshot["command"][0])
    checked(player, snapshot["player"])
    checked(project / ".project-lock.json", snapshot["project"])
    library = player.with_name("lua.dll")
    lua = project / "assets/display.lua"
    markup = project / "assets/timer.rml"
    entry = project / "project.azureproject"
    for path in (entry, markup, lua, library):
        key = path.relative_to(session.parent).as_posix()
        checked(path, snapshot["files"][key])
    actions = load(entry)["runtime"]["input"]
    bindings = controls(markup.read_text(encoding="utf8"), actions)
    require(len(bindings) == 21, "Recheck the installed controls")
    display = lua.read_text(encoding="utf8")
    options = [key for key in actions if key.startswith(("settings-", "display-"))]
    pattern = r"quality|render.?scale|resolution.?scale|渲染质量|分辨率缩放"
    require(not re.search(pattern, " ".join([*bindings, *options, display]), re.I), "Review new graphics controls")
    original = reference(recovery)
    original["pipelineAssets"] = pipelines(recovery)
    spec = dict(playerSHA256=snapshot["player"], projectLockSHA256=snapshot["project"])
    frames = film_evidence(delivery / movie, archive / "evidence", spec)
    run_lua(library, [lua, fixture(bindings)])
    return dict(delivery=6850, identity=spec, reference=original, bindings=bindings,
                recordedPresetSelection=frames, controllerWithInMemorySaves="passed",
                absentFromGraphicsPage=["quality", "renderScale"],
                unverified=["originalAndPortSameInput", "effectiveFrameTime", "effectiveRenderScale",
                            "effectiveQuality", "physicalInput"], enginePoseRegressionOnly=[6626, 6800])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("recovery", "installation", "delivery"):
        parser.add_argument("--" + name, type=Path, required=True)
    print(json.dumps(audit(**vars(parser.parse_args())), indent=2))

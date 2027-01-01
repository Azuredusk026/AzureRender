"""Native editor fixture, published inspection commands and swapchain capture."""
import json
import os
from pathlib import Path
import subprocess
import shutil
import sys
import time
from unittest.mock import patch

from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/python"))
sys.path.insert(0, str(ROOT / "src/plugins/material_graph"))
import engine_paths
from editor_test_host import EditorHost as NativeHost
from graph_input import open_panel
from test_editor_publish_receipt import screenshot
from prepare_reload import prepare


class EditorHost(NativeHost):
    def edit(self, command, passed=True, **parameters):
        # A renderer refresh can advance the revision between the test host's
        # query and its edit RPC. Retry only an explicitly unapplied request.
        for attempt in range(3):
            try:
                result = super().edit(command, passed, **parameters)
            except AssertionError as error:
                if "StaleVersion" not in str(error) or attempt == 2:
                    raise
            else:
                if passed or "StaleVersion" not in str(self.evidence[-1]["response"]):
                    return result
            self.frames(4)
        raise AssertionError("Document did not stabilize")


def component(name, **fields):
    kind = "azure."+name
    return {kind: dict(type=kind, version=2 if name == "camera" else 1, data=fields)}


def fixture(folder, enabled, paired=False):
    assets = folder/"assets"
    assets.mkdir(parents=True)
    file = folder/"project.azureproject"
    plugins = [dict(id="material-graph", enabled=enabled)]
    if paired:
        plugins.append("vfx-editor")
    file.write_text(json.dumps(dict(schemaVersion=1, id="92984b8f-45d2-449d-815e-5aeea89bde7c",
        name="Graph", mounts=[dict(name="assets", path="assets")], startupScene="assets:/test.azurelevel",
        plugins=plugins, runtime=dict(schemaVersion=1, systems=[], input=dict(inspect=[], accept=[])))), encoding="utf-8")

    def camera(node, x, output, **kwargs):
        return dict(id=node, components={
            **component("transform", translation=[x, 0, 5]),
            **component("camera", fieldOfView=40, priority=3),
            **component("camera-output", renderType=output, **kwargs)})

    primitive = "b575c1f2-a222-4405-975a-9a112f427069"
    shutil.copyfile(ROOT/"assets_public/scene_inspector/assets/cube.gltf", assets/"cube.gltf")
    (assets/"cube.gltf.azmeta").write_text(json.dumps(dict(id=primitive, schemaVersion=1,
        dependencies=[], settings={})), encoding="utf-8")

    def cube(node, x, scale):
        return dict(id=node, resourceId=primitive,
                    components=component("transform", translation=[x, 0, 0], rotation=[10, 24, 0], scale=[scale]*3))

    nodes = [camera("base", 0, "base"), camera("layer", 1.2, "overlay", baseCamera="base", inputCamera="target"),
             camera("target", -1.3, "target-texture", target="display"), cube("sample", 0, .72),
             cube("side", -1.6, .32), dict(id="volume", components={
                 **component("transform", translation=[5, 0, 0]),
                 **component("post-process", enabled=True, shape=1, center=[0, 0, 0],
                             halfExtents=[1.1, .68, .5], blendDistance=.45, channelMask=1, exposureEv=.5)})]
    level = dict(schemaVersion=1, id="graph-level", sceneType="sample", nodes=nodes,
                 renderSettings=dict(antiAliasing=0, bloomEnabled=False),
                 resources=[dict(id=primitive, asset=primitive)])
    (assets/"test.azurelevel").write_text(json.dumps(level), encoding="utf-8")
    tex = Image.new("RGB", (8, 2), (24, 32, 255))
    tex.paste((255, 48, 8), (0, 0, 4, 2))
    tex.save(assets/"tiles.png")
    return file


def launch(exe, file, folder, profile=None):
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(folder)
    if profile is None:
        return EditorHost(exe, file, folder, startup_timeout=80)
    # Add the public shader flag to the stock test host's single child process.
    start = subprocess.Popen
    def with_profile(command, *args, **kwargs):
        return start([*command, "--shader-reload", str(profile)], *args, **kwargs)
    with patch("editor_test_host.subprocess.Popen", with_profile):
        return EditorHost(exe, file, folder, startup_timeout=80)


def inspect(host, active, paired=False):
    w = host.workspace()
    assert not w["uiErrors"], w["uiErrors"]
    assert set(w["plugins"]) == ({"material-graph", "vfx-editor"} if paired else {"material-graph"} if active else set())
    assert ("materialGraph" in w) == ("material-graph" in w["panels"]) == active
    commands = {e["id"] for e in host.call("describe")["edits"] if e["id"].startswith("mg.")}
    assert bool(commands) == active
    cats = {e["category"] for e in host.edit("viewport.overlays")}
    assert ("post-process-volume" in cats) == ("camera-stack" in cats) == active
    if not active:
        assert not any(k.startswith("mg.") for k in w["widgets"])
    return w


def activate(host, paired=False):
    inspect(host, True, paired)
    open_panel(host, "material-graph", "mg.overflow")
    host.click("mode.Hand")
    host.edit("viewport.camera-preview", node="base")
    host.edit("node.select", id="sample")
    host.frames(10)
    open_panel(host, "material-graph", "mg.overflow")


def graph_menu(host, key):
    """Reach low-frequency commands through the real overflow popup."""
    show(host, "mg.overflow")
    assert key not in host.workspace()["widgets"], key
    host.click("mg.overflow")
    assert key in host.workspace()["widgets"], key
    host.click(key)


def show(host, widget):
    """Select the visible tab before interacting with its projected controls."""
    if widget not in host.workspace()["widgets"]:
        host.click("tab.viewport" if widget == "viewport.image" else "tab.material-graph")
        host.frames(8)
    return host.workspace()["widgets"][widget]


def wait(host, check, seconds=20):
    end = time.monotonic()+seconds
    while True:
        value = check()
        if value:
            return value
        if time.monotonic() >= end:
            raise AssertionError((host.edit("mg.describe"), host.edit("mg.cameras"),
                                  host.edit("developer.describe"), host.workspace()["feedback"][-4:]))
        host.frames(5)


def capture(host, name):
    with Image.open(screenshot(host, name, keep_pointer=True)) as img:
        return img.convert("RGB")


def crop(image, rect, margin=0):
    x, y, w, h = rect
    return image.crop((round(x+margin), round(y+margin), round(x+w-margin), round(y+h-margin)))


def diff(a, b, minimum=12):
    assert a.size == b.size
    return sum(ImageChops.difference(a, b).convert("L").histogram()[minimum:])


def drag(host, anchor, start, target=None, delta=(0, 0), offset=(0, 0), hold=None):
    widgets = host.workspace()["widgets"]
    def center(widget):
        x, y, w, h = widgets[widget]
        return x+w/2, y+h/2
    x, y = center(anchor)
    a, b = center(start)
    u, v = center(target or start)
    for t, down in ((0, False), (0, True), (.45, True), (1, True), (1, False)):
        host.call("input", event=dict(action="mouse", target=anchor, down=down,
            offset=[a-x+offset[0]+(u-a+delta[0])*t, b-y+offset[1]+(v-b+delta[1])*t]))
        host.frames(3)
        if t == .45 and hold:
            hold()

"""Presentation controls exercised through the editor input and capture endpoints."""

import hashlib
import math

from PIL import Image, ImageChops

from workbench_host import read, require


def changed_pixels(left, right):
    require(left.size == right.size, (left.size, right.size))
    r, g, b = ImageChops.difference(left, right).split()
    return left.width * left.height - ImageChops.lighter(ImageChops.lighter(r, g), b).histogram()[0]


def scrub(client, values):
    """Hold the same grab across all samples, then release it at the last value."""
    width = client.workspace()["widgets"]["npr.strength"][2]
    readings = []
    for value in values:
        target = [round((value - 1) * (width / 2 - 2)), 0]
        client.input("mouse", target="npr.strength", down=True, offset=target)
        readings.append(client.edit("npr.describe")["strength"])
    client.input("mouse", target="npr.strength", down=False, offset=target)
    require(client.edit("npr.describe")["strength"] == readings[-1], "Slider changed on release")
    return readings


def slider(client, value):
    return scrub(client, (value,))[0]


def selected_colors(client, label, widget):
    """Inspect a selected button's fill and border in the captured framebuffer."""
    x, y, w, h = client.workspace()["widgets"][widget]
    with Image.open(client.out / "captures" / (label + ".png")) as shot:
        area = shot.crop((int(x), int(y), math.ceil(x + w), math.ceil(y + h))).convert("RGB")
    colors = area.getcolors(maxcolors=area.width * area.height)
    count, fill = max(colors)
    accents = sum(n for n, (r, g, b) in colors if b >= 220 and b > g > r and b - r > 65)
    require(fill[2] > fill[1] > fill[0] and fill[2] - fill[0] >= 35 and count > w * h * .35 and accents >= w,
            (label, "Selected hover lost its blue fill or border", fill, count, accents))
    return dict(fill=fill, accentPixels=accents)


def stages(client, report):
    for layer in (0, 1, 3, 2, 4, 5):
        widget = f"npr.layer.{layer}"
        client.click(widget)
        state = client.edit("npr.describe")
        require(state["layer"] == layer and state["frozen"] and state["outline"], state)
        client.capture(f"hover-{layer}", keep_hover=True)
        row = report[str(layer)] = selected_colors(client, f"hover-{layer}", widget)
        initial = client.capture(f"stage-{layer}")
        row["restingFill"] = selected_colors(client, f"stage-{layer}", widget)["fill"]
        require(all(h > r for h, r in zip(row["fill"], row["restingFill"])),
                ("Hover did not brighten the selection", layer, row))
        client.click("npr.outline")
        enabled = layer not in (2, 4)
        require(client.edit("npr.describe")["outline"] != enabled, ("outline state", layer))
        if enabled:
            off = client.capture(f"no-crease-{layer}", allow_flat=layer == 5)
            row["outlinePixels"] = changed_pixels(initial, off)
            require(row["outlinePixels"] > 128, (layer, row))
            client.click("npr.outline")
        else:
            client.capture(f"disabled-crease-{layer}", keep_hover=True)
        if layer in (0, 3):
            row["drag"] = scrub(client, (0, .5, 1, 1.5, 2))
            require(row["drag"][0] == 0 and row["drag"][-1] == 2 and
                    all(a < b for a, b in zip(row["drag"], row["drag"][1:])), ("Drag failed", layer, row))
            samples = []
            for value in (0, 1, 2):
                actual = slider(client, value)
                require(abs(actual - value) <= .01, ("lighting slider", layer, actual, value))
                samples.append(client.capture(f"lighting-{layer}-{value}"))
            row["lightingPixels"] = [changed_pixels(a, b) for a, b in zip(samples, samples[1:])]
            require(min(row["lightingPixels"]) > 128, (layer, row))
            client.edit("npr.preview", strength=1)
        else:
            require(slider(client, 0) == 1, ("disabled lighting slider changed", layer))
            client.capture(f"disabled-light-{layer}", keep_hover=True)
    client.click("npr.layer.0")


def overrides(client):
    client.edit("viewport.diagnostic-mode", value=1)
    client.edit("workbench.post.view", view="tone")
    client.frames()
    require("npr.diagnostic.reset" in client.workspace()["widgets"], "No external diagnostic indicator")
    client.click("npr.layer.1")
    require(client.edit("workbench.describe")["postView"] == "output" and
            "npr.diagnostic.reset" not in client.workspace()["widgets"], "Stage selection left a diagnostic active")
    client.edit("viewport.diagnostic-mode", value=0)
    client.frames()
    client.click("npr.diagnostic.reset")
    require("npr.diagnostic.reset" not in client.workspace()["widgets"], "Failed to clear diagnostic zero")
    client.click("npr.layer.0")
    client.edit("workbench.preview", values=dict(renderPath=1, localLightStrength=.5, exposure=.25))
    client.frames()
    require(slider(client, 2) == 2, "Draft did not accept lighting slider")
    client.click("npr.path.release")
    remaining = client.edit("workbench.describe")["overrides"]
    require(remaining == dict(localLightStrength=2, exposure=.25), remaining)
    client.edit("workbench.reset")
    client.frames()
    require(client.edit("npr.describe")["strength"] == 1, "Lost base lighting strength")


def check_study(client, args):
    shots = read(args.project.parent / "npr-study.json")["scenes"]
    state = client.edit("npr.describe")
    ws = client.workspace()
    require(state["scene"] == shots[0]["file"] and not state["frozen"] and state["editorChrome"] == "study" and
            state["preservePathAcrossScenes"] and not state["showPoseToggle"], state)
    require(not {"npr.pose-preset", "npr.time", "play", "simulate", "pause", "step", "stop", "build"} &
            ws["widgets"].keys(), "Hidden controls present")
    require({"save", "toolbar.study-focus", "toolbar.workbench", "toolbar.reset-layout", "menu.Preview"} <=
            ws["widgets"].keys(), "Missing study toolbar or preview menu")
    require(math.isclose(ws["settings"]["editor.scale"]["value"], .82, abs_tol=1e-6)
            and math.isclose(ws["dpi"], max(.75, args.dpi * .82), abs_tol=1e-6), ws["dpi"])
    require(ws["settings"]["editor.language"]["value"] == int(args.english), "Unexpected editor language")
    client.capture("portrait")
    client.click("menu.Preview")
    require({"menu.Play", "menu.Simulate", "menu.Pause", "menu.Step", "menu.Stop", "menu.Publish"} <=
            client.workspace()["widgets"].keys(), "Missing preview menu action")
    for down in (True, False):
        client.input("key", key="Escape", down=down)
    client.click("npr.freeze")
    require(client.edit("npr.describe")["frozen"] and "npr.time" in client.workspace()["widgets"], "Pause failed")
    client.click("npr.reset")
    require(not client.edit("npr.describe")["frozen"], "Reset did not resume the first shot")
    client.click("npr.scene.1")
    client.frames()
    require(client.edit("npr.describe")["scene"] == shots[1]["file"], "Did not switch to detail")
    if args.study_layout_only:
        client.click("npr.layer.2")
        client.input("mouse", target="npr.strength", down=False)
        client.capture("disabled-light-2", keep_hover=True)
        client.click("npr.layer.0")
    else:
        report = client.receipt["stages"] = {}
        stages(client, report)
    overrides(client)
    client.click("npr.path.1")
    client.click("npr.outline")
    client.click("npr.clean")
    require(slider(client, 2) == 2, "Lighting did not reach 2")
    client.click("npr.scene.2")
    client.frames()
    state = client.edit("npr.describe")
    require(state["scene"] == shots[2]["file"] and state["frozen"] and state["seconds"] == .7 and
            state["path"] == 1 and not state["clean"] and not state["outline"] and state["strength"] == 2, state)
    client.click("npr.clean")
    client.click("npr.outline")
    client.edit("npr.preview", strength=1)
    client.click("npr.metrics")
    client.frames()
    ws = client.workspace()
    panel = ws["panels"]["npr-study"]
    require(panel["scrollMax"] == [0, 0] and "npr.time" in ws["widgets"] and "npr.telemetry" in ws["widgets"], panel)
    x, y, w, h = panel["rect"]
    for key, (a, b, width, height) in ws["widgets"].items():
        if key.startswith("npr."):
            require(x <= a and y <= b and a + width <= x + w + 1 and b + height <= y + h + 1, (panel, key))
    client.receipt["studyPanel"] = panel
    hashes = client.receipt["pathPixels"] = []
    for path in range(3):
        client.click(f"npr.path.{path}")
        client.frames(8)
        state = client.edit("npr.describe")
        require(state["path"] == path and state["strength"] == 1 and state["layer"] == 0 and
                state["width"] == 1920 and state["height"] == 1080, state)
        image = client.capture(f"path-{path}")
        hashes.append(hashlib.sha256(image.tobytes()).hexdigest())
    require(len(set(hashes)) == 1, ("Path comparison changed pixels", hashes))
    client.click("npr.telemetry")
    client.frames(12)
    require(client.workspace()["panels"]["render-graph"]["open"] and
            client.edit("graph.describe")["state"]["telemetry"], "Telemetry link failed")
    client.capture("live-telemetry")
    client.click("toolbar.study-focus")
    client.frames()
    require(not client.workspace()["panels"]["render-graph"]["open"], "Study Focus left graph open")
    client.click("npr.scene.0")
    client.frames()
    client.click("toolbar.workbench")
    client.frames(12)
    require(client.workspace()["preset"] == "workbench", "Workbench shortcut failed")
    client.click("toolbar.reset-layout")
    client.frames()
    require(client.workspace()["panels"]["render-graph"]["open"], "Reset lost the workbench layout")
    if client.edit("graph.describe")["state"]["hud"]:
        client.click("graph.hud")
    require("viewport.hud" not in client.workspace()["widgets"] and client.edit("npr.describe")["clean"],
            "Turning off the HUD changed the hidden toolbar")
    client.click("graph.hud")
    widgets = client.workspace()["widgets"]
    require("viewport.hud" in widgets and "mode.Hand" not in widgets and client.edit("npr.describe")["clean"],
            "HUD hidden with toolbar")
    client.capture("workbench-hud")
    client.click("graph.freeze")
    require(client.edit("graph.describe")["state"]["frozen"] and not client.edit("npr.describe")["frozen"],
            "Graph freeze and animation pause should be independent")
    client.click("graph.freeze")
    client.frames()
    require(not client.edit("graph.describe")["state"]["frozen"], "Graph did not resume")

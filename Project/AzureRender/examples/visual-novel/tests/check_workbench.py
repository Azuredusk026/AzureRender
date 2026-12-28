"""Drive the real sequence combo and slider in a managed, isolated workspace."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time
from types import SimpleNamespace

SAMPLE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SAMPLE.parents[1] / "tools"))
from workbench_host import digest, editor, prepare, require, write_json


def exercise(client, proof):
    client.click("menu.View")
    client.click("layout.workbench")
    client.frames(12)
    if "workbench.sequence.node" not in client.workspace()["widgets"]:
        client.click("tab.workbench-presets")
    write_json(client.out / "active.json", client.workspace())
    sequence = client.edit("workbench.sequence")
    require([n["id"] for n in sequence["nodes"]] == ["pan", "signal", "quiet"], sequence)

    def node(index):
        client.click("workbench.sequence.node")
        client.click("workbench.sequence.node." + str(index))
        client.frames()

    def cursor():
        current = client.edit("workbench.sequence")
        return current["node"], current["seconds"]

    slider = "workbench.sequence.time"

    def offset(t):
        width = client.workspace()["widgets"][slider][2]
        # The grab and end padding occupy 16 physical pixels at the fixed 1x DPI.
        return [round((width - 16) * (t - .5)) if t < 1 else int(width / 2) - 2, 0]

    def observe(name, expected):
        client.frames()
        identity, t = cursor()
        state = json.loads(client.query("render.layered2d"))
        require(identity == name and abs(t - expected) < .035, (identity, t, expected))
        require(state["active"] and state["source"] == "preview" and abs(state["seconds"] - t) < .001, state)
        if name == "pan":
            require(abs(state["camera"][0] - 80*t*t*(3-2*t)) < .002, state)
            require(abs(state["lights"][0][0] - 180 - 320*t) < .002, state)
        else:
            require(state["camera"][0] == -16 and state["post"]["bloomLevels"] == 4
                    and state["post"]["lensWeatherFirst"], state)
        return dict(node=identity, seconds=t, render=state)

    def capture(label, name, t, variant):
        sample = observe(name, t)
        ws = client.workspace()
        require(ws["viewportOverlayPolicies"]["grid"] == "all" and "gizmo.center" not in ws["widgets"],
                "3D handles obscured the sequence preview")
        require(sample["render"]["poses"]["face"]["variant"] == variant, sample)
        proof["samples"][label] = sample
        client.capture(label)
        return sample["node"], sample["seconds"]

    node(0)
    client.click(slider, offset=offset(.25))
    capture("slider-talk", "pan", .25, 2)
    client.click(slider, offset=offset(.5))
    before = capture("slider-middle", "pan", .5, 0)

    # A single press must publish intermediate samples and one undo record.
    client.input("mouse", target=slider, down=True, offset=offset(.5))
    client.input("mouse", target=slider, down=True, offset=offset(.6))
    proof["held"] = observe("pan", .6)
    client.input("mouse", target=slider, down=True, offset=offset(.7))
    client.input("mouse", target=slider, down=False, offset=offset(.7))
    after = capture("slider-blink", "pan", .7, 1)
    client.edit("history.undo")
    client.frames()
    require(cursor() == before, ("undo", cursor(), before))
    client.edit("history.redo")
    client.frames()
    require(cursor() == after, ("redo", cursor(), after))
    proof["undoRedo"] = True

    node(1)
    client.click(slider, offset=offset(.3))
    client.frames()
    mid = json.loads(client.query("render.layered2d"))
    require(mid["transition"]["kind"] == "dissolve" and abs(mid["transition"]["progress"]-.5) < .05, mid)
    picker = "workbench.layered.transition"
    client.click(picker)
    client.click(picker+".wipe")
    client.frames()
    wipe = json.loads(client.query("render.layered2d"))
    require(wipe["transition"]["rule"] == "curtain.png" and wipe["transition"]["kind"] == "wipe", wipe)
    require(wipe["seconds"] == mid["seconds"], "Mode selection moved the cursor")
    proof["samples"]["wipe"] = wipe
    client.capture("viewport-wipe")
    client.edit("history.undo")
    client.frames()
    require(json.loads(client.query("render.layered2d"))["transition"] == mid["transition"], "Undo lost the sample")
    client.click(slider, offset=offset(1))
    capture("slider-signal", "signal", 1, 3)
    from PIL import ImageChops
    def switch(key, label, mesh, particles):
        if key:
            client.click("workbench.layered." + key)
        snapshot = observe("signal", 1)
        state = snapshot["render"]
        require(state["meshEnabled"] == mesh and state["particlesEnabled"] == particles, state)
        require(set(state["particleOpacity"]) == {"drizzle", "fireflies", "maple"}, state)
        require(set(state["deform"]) == {"coat", "canal"}, state)
        proof["samples"][label] = snapshot
        view = client.capture(label)
        # The viewport HUD includes live GPU milliseconds in its top 40 pixels.
        return view.crop((0, 44, view.width, view.height))

    full = switch(None, "layers-both", True, True)
    bent = switch("particles", "layers-mesh", True, False)
    static = switch("mesh", "layers-static", False, False)
    falling = switch("particles", "layers-particles", False, True)
    again = switch("mesh", "layers-rewind", True, True)
    require(ImageChops.difference(again, full).getbbox() is None, "Toggling changed the absolute sample")
    proof["pixelChanges"] = {}
    for label, frame in (("mesh", bent), ("particles", falling)):
        delta = ImageChops.difference(frame, static)
        r, g, b = delta.split()
        strongest = ImageChops.lighter(r, ImageChops.lighter(g, b))
        count = delta.width * delta.height - strongest.histogram()[0]
        require(count > 150, (label, count))
        proof["pixelChanges"][label] = count

    client.click("workbench.sequence.node")
    client.click("workbench.sequence.clear")
    client.frames()
    require(cursor() == ("", 0) and not client.query("editor.dirty"), "Preview changed the document")
    ws = client.workspace()
    require(ws["viewportOverlayPolicies"]["grid"] == "all" and "gizmo.center" in ws["widgets"],
            "Level pose did not restore 3D controls")
    require("seconds" not in json.loads(client.query("render.layered2d")), "Sample retained after clear")
    client.capture("level-pose")
    proof["levelPoseRestored"] = True


def run(executable, output):
    settings = SimpleNamespace(exe=executable, project=SAMPLE / "project.azureproject", output=output,
                               mode="layout", validation=False, english=False, profile=False,
                               dpi=1., width=1600, height=1152)
    prepare(settings)
    project = settings.output / "project"
    project.mkdir()
    settings.project = project / settings.project.name
    shutil.copy2(SAMPLE / settings.project.name, settings.project)
    for folder in ("assets", "config"):
        shutil.copytree(SAMPLE / folder, project / folder, ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
    original = {p: digest(p) for p in project.rglob("*") if p.is_file()}
    proof = dict(actions=[], captures={}, samples={}, passed=False)
    try:
        with editor(settings, proof, time.monotonic() + 124) as client:
            exercise(client, proof)
        require(all(digest(p) == value for p, value in original.items()), "Project modified")
        proof.update(sourceUnchanged=True, passed=True)
        print("PASS", len(proof["actions"]), "actions", len(proof["captures"]), "readbacks", proof["shutdown"])
    finally:
        write_json(settings.output / "proof.json", proof)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve())

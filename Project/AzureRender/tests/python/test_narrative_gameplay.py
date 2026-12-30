"""Drive the same declarative contract in Lua and CoreCLR using a real Player."""

import engine_paths
import argparse
from contextlib import contextmanager
from copy import deepcopy
import json
from pathlib import Path
import shutil
import subprocess

from build_managed_scripts import project as managed_project
from fixtures.player_session import playing
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest
from test_narrative_stages import pixels
from test_story_source_reload import changed_pixels

LEVEL = "assets:/shop.azurelevel"


def encode(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")


def use_coreclr(project, descriptor, out, artifacts, dotnet):
    assets = project.parent / "assets"
    compiled = assets / "compiled"
    compiled.mkdir()
    for name in ("Azure.Engine.dll", "Azure.Engine.runtimeconfig.json", "Azure.Engine.deps.json"):
        shutil.copy2(artifacts / name, compiled / name)
    csproj = out / "compile/Narrative.Sample.csproj"
    sources = sorted((project.parent / "managed").glob("*.cs"))
    library = engine_paths.ROOT / "managed/Narrative"
    sources += [library / "GameplayModule.cs", library / "GameplayFrame.cs"]
    # Each replay uses a fresh directory. Give the same sources and generated
    # files stable compiler paths so their debug metadata can be compared.
    properties = {"Deterministic": "true", "PathMap": f"{out}=/_/project,{library}=/_/library"}
    managed_project(csproj, "Narrative.Sample", sources, properties=properties,
                    reference=compiled / "Azure.Engine.dll")
    subprocess.run([dotnet, "build", str(csproj), "-c", "Release", "-o", str(compiled),
                    "--nologo", "-p:NuGetAudit=false", "-p:UseSharedCompilation=false"],
                   check=True, cwd=csproj.parent)
    descriptor["scripting"] = dict(schemaVersion=1, backend="coreclr", module="assets:/compiled/Azure.Engine.dll",
                                   runtimeConfig="assets:/compiled/Azure.Engine.runtimeconfig.json")
    level = assets / "shop.azurelevel"
    document = json.loads(level.read_bytes())
    for node in document["nodes"]:
        name = node["id"].capitalize()
        script = node["components"]["azure.script"]["data"]
        # The director reads the same neutral data tables. The merchant uses
        # the managed API directly, with no dependency on the Lua client.
        if name == "Merchant":
            script.pop("librarySet", None)
            node["components"]["azure.script"]["version"] = 1
        script["asset"] = "assets:/" + name + ".azscript"
        encode(assets / (name + ".azscript"), dict(schemaVersion=1, type="Narrative.Sample." + name,
                                                 assembly="assets:/compiled/Narrative.Sample.dll"))
    encode(level, document)
    assembly = compiled / "Narrative.Sample.dll"
    assert str(out).encode("utf-8") not in assembly.read_bytes(), "Absolute replay directory in assembly"
    return digest(assembly)


@contextmanager
def session(binary, resources, project, out, evidence, name):
    profile = out / "profile"
    trace = evidence["sessions"][name] = {"checks": 0}
    ready = []

    def observe(state):
        assert state["levelReference"] == LEVEL and not state["loading"], state
        assert trace.setdefault("revision", state["levelRevision"]) == state["levelRevision"], state
        assert not state["scriptErrors"] and not state["presentationErrors"] and not state["loadError"], state
        trace["checks"] += 1

    with playing(binary, project, resources, profile, out / name, level_reference=LEVEL,
                 on_ready=lambda _, call: ready.append(call), on_state=observe,
                 expected_audio_starts=0, startup_timeout=52) as (click, press, _, screenshot):
        call = ready[0]

        def settle():
            call("wait-frames", frames=5)
            observe(json.loads(call("query", name="game.state")))

        def snap(key):
            settle()
            image = screenshot(key + ".png")
            evidence["images"][key] = {"file": image.relative_to(out).as_posix(), "sha256": digest(image)}
            return image

        def control(target, key):
            if name == "suspend":
                call("input", domain="game", event={"action": "focus", "focused": True})
                call("wait-frames", frames=2)
                assert json.loads(call("query", name="game.state"))["focused"], (target, "game focus")
                press(key, domain="game")
                trace.setdefault("keys", []).append(key)
            else:
                click(target)
            settle()

        def save(key, *nodes):
            control("vn-save", 83)
            paths = list(profile.glob("project-*/save-narrative2-*.json"))
            assert len(paths) == 1, (key, list(profile.rglob("*.json")), trace)
            path = paths[0]
            assert evidence.setdefault("slot", path.name) == path.name
            envelope = json.loads(path.read_bytes())["payload"]
            assert envelope["version"] == 2 and envelope["scope"] == dict(
                director="director", program="counter", slot="manual"), envelope
            slot = envelope["checkpoint"]
            assert set(slot) == {"version", "story", "signals", "invocations", "work"}, slot
            assert not slot["signals"] and not slot["invocations"], slot
            assert all("ticket" not in row for row in slot["work"]), slot
            story = slot["story"]
            assert story["program"] == "counter" and story["revision"] == 1, slot
            assert tuple(row["position"]["node"] for row in story["frames"]) == nodes, slot
            evidence["saved"][key] = slot
            encode(out / (key + ".json"), slot)
            return slot

        def load():
            control("vn-load", 76)

        yield click, snap, save, load


def verify_offer(slot):
    assert slot["work"] == [{"frame": 0, "module": "shop", "type": "Trade",
                             "state": {"selected": True}}], slot
    assert slot["story"]["frames"][0]["time"] == 0, slot
    assert slot["story"]["board"]["prepared"] and slot["story"]["board"]["coins"] == 5, slot


def replay(binary, resources, project, out, evidence, activate):
    def check_changed(label, before, after, bounds, minimum=128):
        count = changed_pixels(pixels(before, bounds), pixels(after, bounds))
        evidence["pixels"][label] = count
        assert count >= minimum, (label, count)

    activate(evidence["backend"])
    with session(binary, resources, project, out, evidence, "decline") as (click, snap, save, load):
        intro = snap("intro")
        click("vn-next")
        click("trade-leave")
        left = snap("left")
        cancel = save("cancelled", "left")
        status = cancel["story"]
        assert not cancel["work"] and status["board"] == dict(
            coins=5, owned=False, notices=0, prepared=True, events=0), cancel
        assert status["resultType"] == "Trade" and status["result"] == {"paid": 0, "item": ""}, cancel
        check_changed("cancel", intro, left, (80, 443, 600, 535))

    with session(binary, resources, project, out, evidence, "suspend") as (click, snap, save, load):
        click("vn-next")
        offer = snap("offer")
        click("trade-select")
        selected = snap("selected")
        check_changed("selected", offer, selected, (318, 275, 1080, 422))
        held = save("held", "shop")
        verify_offer(held)
        click("trade-leave")
        load()
        restored = snap("restored")
        check_changed("restored", offer, restored, (318, 275, 1080, 422))
        click("trade-signal")
        interrupted = snap("interrupt")
        waiting = save("interrupted", "shop", "ping")
        verify_offer(waiting)
        assert waiting["story"]["frames"][1]["payload"] == {
            "topic": "bell", "source": "shop", "fields": {"balance": 5}}, waiting
        check_changed("interrupt", selected, interrupted, (310, 179, 1140, 415), 10000)

    # A fresh process has no old script locals, transient entities, or request tickets.
    activate(evidence["resumeBackend"])
    with session(binary, resources, project, out, evidence, "resume") as (click, snap, save, load):
        load()
        again = snap("reopened")
        caption = (75, 446, 558, 538)
        assert changed_pixels(pixels(again, caption), pixels(interrupted, caption)) < 15
        click("vn-next")
        click("trade-buy")
        paid = snap("paid")
        purchase = save("purchase", "paid")
        story = purchase["story"]
        assert not purchase["work"] and story["resultType"] == "Trade", purchase
        assert story["result"] == {"item": "Key", "paid": 2}, purchase
        assert story["board"] == dict(coins=3, owned=True, notices=1, prepared=True, events=1), purchase
        check_changed("purchase", left, paid, caption)
        click("trade-signal")
        bell = snap("bell")
        check_changed("signal", paid, bell, caption)
        click("vn-next")
        click("option-1")
        used = snap("used")
        check_changed("conditional", paid, used, caption)
        # Restore the paid branch after consuming the item. Signals already
        # acknowledged before saving must not be emitted a second time.
        load()
        click("option-1")
        after = save("consumed", "used")
        assert after["story"]["board"] == dict(
            coins=3, owned=False, notices=1, prepared=True, events=1), after
        click("vn-next")
        click("trade-signal")
        snap("after-finish")
        final = save("final", "ping")
        assert final["story"]["frames"][0]["payload"] == {
            "source": "shop", "topic": "bell", "fields": {"balance": 3}}, final
        assert final["story"]["board"]["events"] == 2 and not final["story"]["finished"], final


def compare(other, current):
    reference = json.loads(other.read_bytes())
    assert reference["binary"] == current["binary"] and reference["shared"] == current["shared"]
    assert reference["slot"] == current["slot"] and reference["backend"] != current["backend"]
    if current["resumeBackend"] != current["backend"]:
        assert (reference["backend"], reference["resumeBackend"]) == (current["resumeBackend"], current["backend"])
        assert reference["assembly"] == current["assembly"], "Managed gameplay builds differ"
        assert reference["bindings"] == current["bindings"], "Managed engine bindings differ"
    assert set(reference["images"]) == set(current["images"])

    # Non-suspended dialogue runs at the Player's presentation rate. A
    # suspended command must stay exactly at its initial time in both runs.
    def checkpoints(run):
        saved = deepcopy(run["saved"])
        for data in saved.values():
            held = {row["frame"] for row in data["work"]}
            for i, frame in enumerate(data["story"]["frames"]):
                if i in held:
                    assert frame["time"] == 0, frame
                else:
                    del frame["time"]
        return saved

    assert checkpoints(reference) == checkpoints(current), "Cross-runtime save mismatch"
    for key, image in reference["images"].items():
        assert image["sha256"] == current["images"][key]["sha256"], ("Cross-runtime frame mismatch", key)
    current["comparison"] = {"reference": digest(other), "frames": len(current["images"]),
                             "saves": len(current["saved"])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=engine_paths.ROOT / "examples/narrative")
    parser.add_argument("--backend", choices=("lua", "coreclr"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--resume-backend", choices=("lua", "coreclr"),
                        help="Change script runtime before reopening the suspended save")
    parser.add_argument("--dotnet", default="dotnet")
    parser.add_argument("--resource-root", type=Path, help="Resource directory when testing a pinned Player")
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--compare", type=Path, help="Compare the other backend's gameplay.json")
    args = parser.parse_args()
    binary = args.binary.resolve()
    resources = args.resource_root.resolve() if args.resource_root else binary.parent
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    project = copy_project(args.project.resolve(), out / "商店", entry="shop.azureproject")
    descriptor = json.loads(project.read_bytes())
    assert descriptor["startupScene"] == LEVEL
    evidence = {"binary": digest(binary), "backend": args.backend, "sessions": {},
                "images": {}, "pixels": {}, "saved": {}}
    evidence["resumeBackend"] = args.resume_backend or args.backend
    assets = project.parent / "assets"
    level = assets / "shop.azurelevel"
    modules = {"lua": (project.read_bytes(), level.read_bytes())}
    if "coreclr" in (args.backend, evidence["resumeBackend"]):
        artifacts = args.artifacts.resolve() if args.artifacts else resources / "managed/coreclr"
        evidence["assembly"] = use_coreclr(project, descriptor, out, artifacts, args.dotnet)
        evidence["bindings"] = digest(assets / "compiled/Azure.Engine.dll")
        modules["coreclr"] = (json.dumps(descriptor, indent=2).encode("utf-8"), level.read_bytes())

    def activate(backend):
        # Only between Player processes. The project ID, save, graph and shared
        # tables remain unchanged. Only the script runtime and its entries vary.
        manifest, script_entries = modules[backend]
        project.write_bytes(manifest)
        level.write_bytes(script_entries)
        if backend == "lua":
            assert digest(project) == digest(args.project / project.name)
            assert digest(level) == digest(args.project / "assets" / level.name)
        evidence.setdefault("launches", []).append(dict(backend=backend, scene=digest(level),
                                                        manifest=digest(project)))

    inputs = sorted(assets.glob("shop*.azluadata")) + [assets / "shop.rml", assets / "shop.azure2d",
                                                       assets / "shop.azlualibs"]
    evidence["shared"] = {path.name: digest(path) for path in inputs}
    replay(binary, resources, project, out, evidence, activate)
    assert digest(binary) == evidence["binary"]
    assert evidence["shared"] == {path.name: digest(path) for path in inputs}
    if args.compare:
        compare(args.compare, evidence)
    encode(out / "gameplay.json", evidence)
    print(args.backend, "->", evidence["resumeBackend"], "verified", len(evidence["sessions"]), "Player sessions,",
          len(evidence["saved"]), "save checkpoints and", len(evidence["images"]), "frames")


if __name__ == "__main__":
    main()

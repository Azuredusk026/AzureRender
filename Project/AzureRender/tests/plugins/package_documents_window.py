"""Exercise Save All, unsaved confirmation and both preview modes in a real editor."""
import json
import shutil
from plugin_host import EditorHost, arguments, capture, project, report, wait_for
from studio_window_menu import open_plugin_panel


def exercise(executable, root):
    _, manifest = project(root, ["ui-editor", "animator_graph", "audio_mixer", "narrative", "vfx-editor"])
    assets = manifest.parent / "assets"
    graph = assets / "graph.azureanim"
    graph.write_text(json.dumps(dict(schemaVersion=6, initial="Idle", parameters=[], transitions=[],
                                     states=[dict(name="Idle", clip=0)])), encoding="utf-8")
    scene = assets / "scene.azurelevel"
    initial = scene.read_bytes(), scene.stat().st_mtime_ns
    destination = root / "other"
    shutil.copytree(manifest.parent, destination, ignore=shutil.ignore_patterns(".azure"))
    clean = destination / manifest.name
    clean.write_text(json.dumps(dict(json.loads(clean.read_bytes()), plugins=[], name="Clean")), encoding="utf-8")
    captures = []
    with EditorHost(executable, manifest, root, startup_timeout=80, close_policy="ask") as host:
        host.frames()
        assert len(host.edit("package.list")["warnings"]) == 2
        host.edit("ui.open", document="assets:/new.rml", create=True)
        host.edit("ui.insert", kind="text")
        host.edit("animator.open", asset="assets:/graph.azureanim")
        host.edit("animator.parameter.add", fields=dict(name="flag", type="bool"))
        host.edit("mixer.control", bus="BGM", gain=.375)
        before = host.edit("document.dirty")
        assert before["pluginCount"] == 3 and not before["sceneCount"], before
        host.edit("package.set", passed=False, id="animator-graph", enabled=False)
        host.edit("project.open", path=str(clean))
        wait_for(host, lambda ws: "document.cancel" in ws["widgets"], 5)
        captures.append(capture(host, "unsaved-switch"))
        host.click("document.cancel")
        host.frames()
        assert host.edit("document.dirty") == before

        for down in (True, False):
            host.call("input", event=dict(action="key", key="S", down=down, ctrl=down, shift=down))
            host.frames(4)
        after = host.edit("document.dirty")
        assert after["count"] == 0, after
        assert initial == (scene.read_bytes(), scene.stat().st_mtime_ns)
        assert (assets/"new.rml").stat().st_size > 0
        assert json.loads(graph.read_bytes())["parameters"][0]["name"] == "flag"
        assert json.loads((assets/"Mix.azuremix").read_bytes())["buses"]["BGM"]["gain"] == .375

        open_plugin_panel(host, "vfx-editor")
        shown = wait_for(host, lambda ws: "vfx.create" in ws["widgets"], 5)
        assert shown["panels"]["viewport"]["selected"] and "viewport.image" in shown["widgets"]
        assert not shown["panels"]["vfx-editor"]["docked"]
        assert host.edit("preview.modes")["active"] == "narrative"
        host.click("vfx.create")
        host.frames()
        assert host.edit("preview.modes")["active"] == "vfx-editor"
        assert host.edit("vfx.describe")["playing"]
        host.click("vfx.overflow")
        host.click("preview.mode.narrative")
        host.frames()
        assert host.edit("preview.modes")["active"] == "narrative"
        frozen = host.edit("vfx.describe")["seconds"]
        host.frames(12)
        assert host.edit("vfx.describe")["seconds"] == frozen
        captures.append(capture(host, "preview-narrative"))
        host.click("vfx.overflow")
        host.click("preview.mode.vfx-editor")
        host.frames(10)
        resumed = host.edit("vfx.describe")["seconds"]
        assert resumed > frozen > 0, (frozen, resumed)
        captures.append(capture(host, "preview-vfx"))
        host.click("vfx.pause")
        assert set(host.edit("preview.modes")["available"]) == {"narrative", "vfx-editor"}
        # Close the floating particle editor before using the right edge of the mixer dock.
        _, _, width, height = host.workspace()["widgets"]["panelrect.vfx-editor"]
        host.click("panelrect.vfx-editor", offset=[width / 2 - 14, 10 - height / 2])
        wait_for(host, lambda ws: not ws["panels"]["vfx-editor"]["open"], 5)
        open_plugin_panel(host, "audio-mixer")
        wait_for(host, lambda ws: "audio.overflow" in ws["widgets"], 5)
        host.click("audio.overflow")
        panel = wait_for(host, lambda ws: "audio.copy" in ws["widgets"], 5)
        assert "audio.path" not in panel["widgets"]
        host.click("audio.copy")
        assert json.loads((assets/"Mix2.azuremix").read_bytes())["buses"]["BGM"]["gain"] == .375
        for preset in ("assets:/Mix.azuremix", "assets:/Mix2.azuremix"):
            host.click("audio.overflow")
            host.click("audio.preset")
            host.click("audio.preset."+preset)
            assert host.edit("mixer.describe")["preset"] == preset
        host.edit("mixer.control", bus="BGM", gain=.5)
        host.edit("document.close")
        wait_for(host, lambda ws: "document.cancel" in ws["widgets"], 5)
        captures.append(capture(host, "unsaved-exit"))
        host.click("document.cancel")
        host.frames()
        host.edit("project.open", path=str(clean))
        wait_for(host, lambda ws: "document.discard" in ws["widgets"], 5)
        host.click("document.save")
        wait_for(host, lambda ws: not ws["plugins"] and not ws["documentGuard"], 15)
        assert json.loads((assets/"Mix.azuremix").read_bytes())["buses"]["BGM"]["gain"] == .375
        assert json.loads((assets/"Mix2.azuremix").read_bytes())["buses"]["BGM"]["gain"] == .5
        assert not host.edit("document.dirty")["count"]
        host.edit("preview.modes", passed=False)
        host.edit("mixer.describe", passed=False)
    report(root, dict(captures=captures, before=before, after=after, frozen=frozen, resumed=resumed))


if __name__ == "__main__":
    exercise(*arguments())

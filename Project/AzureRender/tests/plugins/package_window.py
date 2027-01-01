"""Run through dispatch.py against a fresh editor project and real ImGui controls."""
import json
from plugin_host import EditorHost, arguments, capture, project, report, wait_for
from studio_window_menu import CATEGORIES

PACKAGES = ["narrative", "ui-editor", "unity-import", "animator-graph",
            "audio-mixer", "vfx-editor", "material-graph", "npr-study"]


def exercise(executable, root):
    _, manifest = project(root, [])
    original = json.loads(manifest.read_bytes())
    captures = []
    contributions = {}
    with EditorHost(executable, manifest, root, startup_timeout=85) as host:
        host.frames()
        state = host.workspace()
        assert state["plugins"] == [] and "npr-study" not in state["panels"]
        assert not state["panels"]["package-manager"]["open"]

        def commands():
            return {op["id"] for op in host.call("describe")["edits"]}

        baseline = commands()
        assert not any(key.startswith("npr.") for key in baseline)
        catalog = host.edit("package.list")
        assert [p["id"] for p in catalog["packages"]] == PACKAGES, catalog
        for row in catalog["packages"]:
            assert all(row[k] for k in ("chinese", "english", "summary", "version"))
            assert row["dependencies"] == [] and not row["enabled"]
        host.click("menu.View")
        host.click("menu.packages")
        wait_for(host, lambda ws: "package.toggle.narrative" in ws["widgets"], 5)
        captures.append(capture(host, "packages-empty"))

        def toggle(key, enabled):
            widget = "package.toggle." + key
            ws = host.workspace()
            window = ws["panels"]["package-manager"]
            assert window["open"] and window["selected"], window
            _, y, _, height = window["rect"]
            if widget not in ws["widgets"] or ws["widgets"][widget][1] > y + height - 36:
                host.click("package.search")
                for down in (True, False):
                    host.call("input", event=dict(action="key", key="A", ctrl=down, down=down))
                    host.frames(2)
                host.call("input", event=dict(action="text", text=key))
                host.frames(4)
            host.click(widget)
            host.frames()
            status = host.edit("package.list")
            assert not status["pending"] and not status["error"], status
            assert (key in status["active"]) == enabled, (key, status)
            ws = host.workspace()
            assert not ws["uiErrors"], ws["uiErrors"]
            assert (key in ws["toolGroups"]) == enabled, ws["toolGroups"]
            groups = host.edit("plugin.describe")["windowGroups"]
            registered = [panel for items in groups.values() for panel in items]
            assert sorted(registered) == sorted(panel for items in ws["toolGroups"].values() for panel in items)
            if enabled:
                expected_category = {
                    "narrative": "Narrative", "ui-editor": "UI Toolkit", "unity-import": "General",
                    "animator-graph": "Animation", "audio-mixer": "Audio", "vfx-editor": "Effects",
                    "material-graph": "Rendering", "npr-study": "Rendering",
                }[key]
                assert set(ws["toolGroups"][key]) <= set(groups[expected_category]), (key, groups)
                for name, panels in groups.items():
                    expected = set(panels).intersection(ws["toolGroups"][key])
                    if not expected:
                        continue
                    host.click("menu.View")
                    host.click("menu.window." + CATEGORIES[name])
                    widgets = host.workspace()["widgets"]
                    assert all("panel." + panel in widgets for panel in expected), (key, expected)
                    # Return to Package Manager through the live menu. Hovering the
                    # category can reopen the child between two Escape events.
                    host.click("menu.packages")
                    assert "menu.window.general" not in host.workspace()["widgets"]
            return ws

        for key in PACKAGES:
            ws = toggle(key, True)
            panels = ws["toolGroups"][key]
            extra = commands() - baseline
            assert extra, key
            contributions[key] = dict(panels=panels, commands=sorted(extra))
            assert panels and all(p in ws["panels"] for p in panels)
            if key == "npr-study":
                assert host.edit("npr.describe")["active"] is False
            if key == "audio-mixer":
                captures.append(capture(host, "packages-active"))
            ws = toggle(key, False)
            assert not any(p in ws["panels"] for p in panels)
            assert not ws["plugins"] and commands() == baseline, key
            assert set(ws["panels"]) == set(state["panels"]), key
            if key == "npr-study":
                host.edit("npr.describe", passed=False)
                host.edit("npr.preview", passed=False, path=0)

        # Check cumulative contributions too. The preview commands are shared
        # and must stay available until their last provider is removed.
        live = set()
        for enabled, order in ((True, PACKAGES), (False, reversed(PACKAGES))):
            for key in order:
                ws = toggle(key, enabled)
                if enabled:
                    live.add(key)
                else:
                    live.remove(key)
                assert set(ws["plugins"]) == live == set(ws["toolGroups"])
                expected = baseline.union(*(contributions[k]["commands"] for k in live))
                panels = set(state["panels"]).union(*(contributions[k]["panels"] for k in live))
                assert commands() == expected, key
                assert set(ws["panels"]) == panels, key
                if len(live) == len(PACKAGES):
                    captures.append(capture(host, "packages-all"))
                    assert set(host.edit("preview.modes")["available"]) == {"narrative", "vfx-editor"}

        host.click("package.search")
        for down in (True, False):
            host.call("input", event=dict(action="key", key="A", ctrl=down, down=down))
            host.frames(2)
        host.call("input", event=dict(action="text", text="ui-editor"))
        host.frames(4)
        filtered = toggle("ui-editor", True)
        assert "package.toggle.narrative" not in filtered["widgets"]
        host.click("package.enabled-only")
        filtered = toggle("ui-editor", False)
        assert not any(key.startswith("package.toggle.") for key in filtered["widgets"])
        assert commands() == baseline
        saved = json.loads(manifest.read_bytes())
        assert [entry["id"] for entry in saved["plugins"]] == PACKAGES
        assert all(not entry["enabled"] for entry in saved["plugins"])
        assert dict(saved, plugins=[]) == original
    with EditorHost(executable, manifest, root/"reopen", startup_timeout=60) as host:
        host.frames()
        assert host.workspace()["plugins"] == []
        assert not host.edit("package.list")["warnings"]
    report(root, dict(packages=PACKAGES, contributions=contributions, captures=captures, reopened=True))


if __name__ == "__main__":
    exercise(*arguments())

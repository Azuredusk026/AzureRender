"""Run through dispatch.py against a fresh editor project and real ImGui controls."""
import json
from plugin_host import EditorHost, arguments, capture, project, report, wait_for

PACKAGES = ["narrative", "ui-editor", "unity-import", "animator-graph",
            "audio-mixer", "vfx-editor", "material-graph", "npr-study"]


def exercise(executable, root):
    _, manifest = project(root, [])
    original = json.loads(manifest.read_bytes())
    captures = []
    with EditorHost(executable, manifest, root, startup_timeout=85) as host:
        host.frames()
        state = host.workspace()
        assert state["plugins"] == [] and "npr-study" not in state["panels"]
        assert not state["panels"]["package-manager"]["open"]
        host.edit("npr.describe", passed=False)
        catalog = host.edit("package.list")
        assert [p["id"] for p in catalog["packages"]] == PACKAGES, catalog
        for row in catalog["packages"]:
            assert all(row[k] for k in ("chinese", "english", "summary", "version"))
            assert row["dependencies"] == [] and not row["enabled"]
        host.click("menu.Tools")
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
            return ws

        for key in PACKAGES:
            ws = toggle(key, True)
            panels = ws["toolGroups"][key]
            assert panels and all(p in ws["panels"] for p in panels)
            if key == "npr-study":
                assert host.edit("npr.describe")["active"] is False
            if key == "audio-mixer":
                captures.append(capture(host, "packages-active"))
            ws = toggle(key, False)
            assert not any(p in ws["panels"] for p in panels)
            assert not ws["plugins"]
            if key == "npr-study":
                host.edit("npr.describe", passed=False)
                host.edit("npr.preview", passed=False, path=0)
        saved = json.loads(manifest.read_bytes())
        assert [entry["id"] for entry in saved["plugins"]] == PACKAGES
        assert all(not entry["enabled"] for entry in saved["plugins"])
        assert dict(saved, plugins=[]) == original
    with EditorHost(executable, manifest, root/"reopen", startup_timeout=60) as host:
        host.frames()
        assert host.workspace()["plugins"] == []
        assert not host.edit("package.list")["warnings"]
    report(root, dict(packages=PACKAGES, captures=captures, reopened=True))


if __name__ == "__main__":
    exercise(*arguments())

"""Drive the importer tab, including cancellation, publication and unloading the plugin."""
import json
from pathlib import Path

from plugin_host import EditorHost, arguments, capture, enter, focus, project, report, wait_for


def exercise(executable, root):
    source, manifest = project(root, ["unity_import"], scene="Gallery")
    target = root / "导入结果"
    captures = []
    with EditorHost(executable, manifest, root, startup_timeout=80) as host:
        focus(host, "unity-import", "unity.source")
        enter(host, "unity.source", source)
        host.click("unity.scan")
        wait_for(host, lambda s: s["unityImport"]["state"] == "completed")
        groups = host.edit("unity.status")["inventory"]["groups"]
        assert [len(groups[k]) for k in ("scenes", "materials", "animations", "ui")] == [4, 3, 3, 1]
        for key in ("materials", "animations", "ui", "scenes"):
            host.click("unity."+key)
            if key == "materials":
                captures.append(capture(host, "unity-materials"))
        host.click("unity.scene.1")
        assert host.workspace()["unityImport"]["scene"] == "Assets/Mechanism.unity"
        host.click("unity.next")
        enter(host, "unity.target", target)
        host.click("unity.strict")
        host.call("input", event=dict(action="click", target="unity.import"))
        host.frames(4)
        host.call("input", event=dict(action="click", target="unity.cancel"))
        cancelled = wait_for(host, lambda s: s["unityImport"]["state"] == "cancelled")["unityImport"]
        assert not target.exists() and not list(root.glob(".azure-unity-*"))
        host.click("unity.import")
        state = wait_for(host, lambda s: s["unityImport"]["state"] in ("completed", "failed"))
        assert state["unityImport"]["state"] == "completed", state["unityImport"]
        result = host.edit("unity.status")
        assert result["task"] != cancelled["task"]
        assert result["progress"] == 1 and result["summary"]["meshes"] and len(result["log"]) >= 5
        published = target / "project.azureproject"
        assert Path(result["project"]) == published
        assert len(json.loads((target/"assets/motion-51.json").read_bytes())["graphLayers"]) == 4
        assert not list(root.glob(".azure-unity-*"))
        assert json.loads((target/"unity-import.json").read_bytes())["scene"] == "Assets/Mechanism.unity"
        captures.append(capture(host, "unity-ready"))
        host.click("unity.open")
        final = wait_for(host, lambda s: Path(s["project"]["path"]) == published)
        assert not final["plugins"] and "unity-import" not in final["panels"]
        assert "unityImport" not in final and final["project"]["name"] == "Mechanism"
        captures.append(capture(host, "unity-open"))
    report(root, dict(inventory={k:len(v) for k,v in groups.items()}, cancelled=True, retried=result["summary"],
                      opened=final["project"], captures=captures))


if __name__ == "__main__":
    exercise(*arguments())

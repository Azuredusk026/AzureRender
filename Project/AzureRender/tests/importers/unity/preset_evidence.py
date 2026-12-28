"""Drive timer settings through the mounted native UI and reopen isolated slots in a second process."""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess

from arrival_evidence import Package, read


def _sha(path):
    return sha256(path.read_bytes()).hexdigest()


def _steps(view, first):
    timer = view["timers"]
    config, settings = timer["storage"], timer["settings"]
    panel = config["panel"]
    switches = {s["timerMode"]: s["trigger"] for s in view["switches"] if "timerMode" in s}
    interval, elapsed = timer["interval"], timer["elapsed"]
    operations = []

    def observe(key, expected, kind="visible"):
        operations.append(dict(id=key, op=kind, expect=expected))

    def click(key, frames=2):
        operations.append(dict(id=key, op="click", action="ui.click:" + key, frames=frames))

    def fill(key, text, enter=False, expected=None):
        item = dict(id=key, op="type", characters=list(map(ord, text)), commit=enter,
                    expect=text if expected is None else expected)
        if enter:
            item["action"] = "ui.click:" + panel + "-blur"
        operations.append(item)

    values = {"work": str(settings["work"]["max"]), "rest": str(settings["rest"]["min"]),
              "loops": str(settings["loops"]["max"]), "name": "午后专注"}
    focus = panel + "-" + config["slots"][-1] + "-"
    other = panel + "-" + config["slots"][0] + "-"
    observe(panel, False)
    observe(config["group"], True)
    if first:
        observe(interval["controller"], True)
        observe(elapsed["controller"], False)
        click(interval["edit"])
        observe(panel, True)
        observe(panel + "-error", False)
        for slot in config["slots"]:
            prefix = panel + "-" + slot + "-"
            observe(prefix + "name", "", "input")
            for key, row in settings.items():
                observe(prefix + key, str(row["preset"]), "input")
        fill(other + "name", "休息", True)
        fill(other + "work", "0", True, str(settings["work"]["preset"]))
        observe(panel + "-error", True)
        fill(other + "work", "11", True)
        observe(panel + "-error", False)
        for key, value in values.items():
            fill(focus + key, value)
        click(focus + "start")
        observe(panel, False)
        observe(interval["run"], True)
        observe(config["group"], False)
        observe(interval["counter"], "1/" + values["loops"], "text")
        click(interval["pause"])
        observe(interval["shade"], True)
        click(interval["pause"])
        observe(interval["shade"], False)
        click(interval["reset"])
        observe(config["group"], True)
        for key, row in settings.items():
            observe(row["summary"], values[key], "text")
        click(switches[config["modes"]["elapsed"]])
        observe(elapsed["controller"], True)
        observe(interval["edit"], False)
    else:
        observe(elapsed["controller"], True)
        observe(interval["controller"], False)
        click(elapsed["start"])
        observe(config["group"], False)
        click(elapsed["reset"])
        observe(config["group"], True)
        click(switches[config["modes"]["interval"]])
        for key, row in settings.items():
            observe(row["summary"], values[key], "text")
        click(interval["edit"])
        for key, value in values.items():
            observe(focus + key, value, "input")
        observe(other + "name", "休息", "input")
        observe(other + "work", "11", "input")
        click(settings["work"]["down"])
        observe(settings["work"]["text"], str(int(values["work"]) - 1), "text")
        fill(other + "rest", "4")
        click(panel + "-save")
        observe(panel, False)
        click(interval["edit"])
        observe(other + "rest", "4", "input")
        fill(other + "name", "退出保存")
    return operations, values


def verify(project, binary, runtime, directory, prefix):
    if not re.fullmatch(r"probe-[a-z0-9-]{1,18}", prefix):
        raise ValueError("Expected a private test slot prefix")
    manifest = read(project / "unity-import.json")
    ui, = manifest["uiMounts"]
    package = Package(project / "assets", manifest["outputs"])
    config = read(project / "project.azureproject")
    if _sha(project / "project.azureproject") != manifest["outputs"]["project.azureproject"]:
        raise ValueError("Unexpected project")
    mounted = package.load(config["startupScene"])
    owner, = [obj["components"] for obj in mounted["nodes"] if "azure.game-ui" in obj.get("components", {})]
    if (owner["azure.game-ui"]["data"]["asset"] != ui["rml"]
            or owner["azure.script"]["data"]["librarySet"] != ui["librarySet"]
            or owner["azure.script"]["data"]["asset"] != ui["script"]):
        raise ValueError("Expected the published interactive project")
    libraries = package.load(ui["librarySet"])
    if dict((row["name"], row["asset"]) for row in libraries["tables"])["canvas"] != ui["table"]:
        raise ValueError("Mismatched Canvas dataset")
    for uri in (ui["rml"], ui["rcss"], ui["script"], *libraries["libraries"]):
        package.raw(uri)
    expected = ui["rml"].removesuffix(".rml") + ".controls.json"
    if ui["controls"] != expected:
        raise ValueError("Unrelated Canvas control list")
    controls = package.assets / expected[8:]
    if (controls.resolve(strict=True).parent != package.assets or controls.is_symlink()
            or _sha(controls) != manifest["outputs"]["assets/" + controls.name]):
        raise ValueError("Unexpected Canvas control list")
    package.hashes[expected] = _sha(controls)
    index = read(controls)
    if index["canvas"] != ui["id"] or len(index["controls"]) != ui["controlCount"]:
        raise ValueError("Canvas control count or owner mismatch")
    view = package.load(ui["table"])["value"]
    storage = view["timers"]["storage"]
    name = prefix + "-" + view["account"]["slot"]
    folder = directory / ("project-" + config["id"].encode().hex())
    if not folder.is_dir() or folder.resolve().parent != directory or list(folder.glob("*" + prefix + "-*")):
        raise ValueError("Choose an unused prefix and an existing isolated test root")
    path = folder / ("save-" + name + ".json")
    before = {file: _sha(file) for file in folder.glob("save-*.json")}
    result = dict(manifest=_sha(project / "unity-import.json"), executable=_sha(binary),
                  canvas=ui["table"], resources=package.hashes, prefix=prefix, sessions=[])
    env = dict(os.environ, PATH=str(runtime) + os.pathsep + os.environ["PATH"])
    font = Path(__file__).resolve().parents[3] / "assets_public" / "fonts" / "LatoLatin-Regular.ttf"
    previous = None
    try:
        for width in (1280, 854):
            first = previous is None
            steps, values = _steps(view, first)
            actions = {op["action"] for op in steps if "action" in op}
            if not actions <= config["runtime"]["input"].keys() or not actions <= set(ui["actions"]):
                raise ValueError("Unregistered timer command")
            spec = dict(project=str(project / "project.azureproject"), canvas=ui["table"], prefix=prefix,
                        document=ui["rml"], font=str(font), clock="20270309122000", width=width,
                        saveRoot=str(directory), steps=steps, expected=previous)
            proc = subprocess.run([str(binary)], cwd=runtime, input=json.dumps(spec).encode(), env=env,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=70)
            if proc.returncode:
                detail = (proc.stdout + proc.stderr).decode("utf8", "replace")
                raise ValueError(f"Canvas host failed at {width} ({proc.returncode}) " + detail[-1400:])
            row = json.loads(proc.stdout.splitlines()[-1])
            payload = row.pop("payload")
            if (row["slot"] != name or len(row["steps"]) != len(steps) or not payload
                    or read(path) != {"schemaVersion": 1, "payload": payload}):
                raise ValueError("Native save and UI observations disagree")
            if previous and payload[1] <= previous[1]:
                raise ValueError("Second session did not commit")
            preferences = dict(payload[6])
            expected = dict(values, work=int(values["work"]), rest=int(values["rest"]), loops=int(values["loops"]))
            key = storage["prefix"]
            last = storage["slots"][-1] + "/"
            head = storage["slots"][0] + "/"
            records = {last + k: v for k, v in expected.items()}
            records.update({head + "name": "休息" if first else "退出保存", head + "work": 11,
                            "work": expected["work"] - int(not first),
                            "loops": expected["loops"], "rest": expected["rest"],
                            "mode": storage["modes"]["elapsed" if first else "interval"]})
            if not first:
                records[head + "rest"] = 4
            for field, value in records.items():
                if preferences.get(key + field) != value:
                    raise ValueError(f"Saved value mismatch for {field}")
            row.update(save=_sha(path), revision=payload[1], fields=records,
                       actions=sum(len(s["actions"]) for s in row["steps"]))
            result["sessions"].append(row)
            previous = payload
    finally:
        if any(not file.exists() or _sha(file) != digest for file, digest in before.items()):
            raise ValueError("An existing save changed")
    result.update(originalSlotsUnchanged=len(before), save=path.name)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("project", "binary", "runtime", "directory"):
        parser.add_argument(arg, type=lambda p: Path(p).resolve(strict=True))
    parser.add_argument("prefix")
    print(json.dumps(verify(**vars(parser.parse_args())), ensure_ascii=False, indent=2))

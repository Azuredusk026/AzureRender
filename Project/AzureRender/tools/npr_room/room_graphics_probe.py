"""Compile and run the Room preview against the local Windows GameUi libraries."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from .room_graphics_options import assemble_preview
from .room_parity_audit import checked, load, require


ENGINE = Path(__file__).resolve().parents[2]
SOURCE = Path(__file__).with_suffix(".cpp")
BRIDGE = """
local state = {mode=0, resolution=3, locale=3, vsync=false, alwaysOnTop=false,
               activeFrameRate=60, inactiveFrameRate=24}
local node = {
    get=function(_, c, key) return state[key] end,
    set=function(_, c, key, value) state[key]=value end
}
local saves, pending = {}, {}
writes=0
self = {
    find=function(_, name) assert(name=="room-display-window"); return node end,
    pressed=function(_, key)
        for _,action in ipairs(pending) do
            if action==key then return true end
        end
        return false
    end,
    ui_class=function(_, ...) bridge("class", ...) end,
    ui_text=function(_, ...) bridge("text", ...) end,
    ui_focus=function(_, ...) bridge("focus", ...) end,
    ui_visible=function(_, ...) bridge("visible", ...) end,
    ui_value=function(_, ...) return bridge("value", ...) end,
    ui_set_value=function(_, ...) bridge("set", ...) end,
    read_save=function(_, name) return saves[name] end,
    try_write_save=function(_, name, data)
        if reject then return false end
        saves[name]=data
        writes=writes+1
        return true
    end
}
bridge("text", "settings-presets-title", "帧率预设")
bridge("text", "settings-rates-reset", "恢复默认帧率")
init()
function tick(...)
    pending={...}
    update()
    local request=graphicsRequest()
    committed=request["render.scalePercent"]
    local saved=saves["room-graphics-options"]
    if saved then
        assert(saved[3]==request["render.scalePercent"] and qualityNames[saved[2]+1]==request.quality)
    end
end
"""


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def compile_probe(build, output, env, *, source=SOURCE, target="AzureGameUiTests"):
    cache = (build / "CMakeCache.txt").read_text(encoding="utf8")

    def setting(key):
        return Path(re.search(r"^" + key + r":\w+=(.+)$", cache, re.M)[1])

    compiler = setting("CMAKE_CXX_COMPILER")
    vcvars = compiler.parents[6] / "Auxiliary/Build/vcvars64.bat"
    setup = subprocess.check_output(f'call "{vcvars}" >nul && set', shell=True, cwd=output, env=env)
    for line in setup.decode("mbcs").splitlines():
        key, sep, value = line.partition("=")
        if key and sep:
            env[key.upper()] = value
    prefix = setting("VCPKG_INSTALLED_DIR") / "x64-windows"
    ninja = (build / "build.ninja").read_text(encoding="utf8")
    spec = ninja.split(f"build {target}.exe:", 1)[1].split("  LINK_LIBRARIES = ", 1)[1].splitlines()[0]
    libraries = [str(build / name) if (build / name).is_file() else name for name in spec.split()]
    args = [str(compiler), "/nologo", "/std:c++17", "/MD", "/EHsc", "/utf-8", "/W4", "/WX", "/DNDEBUG",
            "/I" + str(ENGINE / "src"), "/external:W0", "/external:I" + str(prefix / "include"),
            str(source), "/Fe:probe.exe", "/link", "/INCREMENTAL:NO", str(prefix / "lib/lua.lib"), *libraries]
    with (output / "build.log").open("wb") as log:
        subprocess.run(args, cwd=output, env=env, check=True, stdout=log, stderr=subprocess.STDOUT, timeout=85)


def check_layout(result, width, height):
    require("error" not in result, result.get("error", "Unexpected error"))
    panel = result["panel"]
    controls = result["bounds"]
    require(len(controls) == 22 and len(result["clicks"]) == 10, "Incomplete control sample")
    for key, (x, y, w, h) in controls.items():
        require(w > 0 and h > 0 and x >= 0 and y >= 0 and x+w <= width and y+h <= height, f"Clipped: {key}")
        require(x >= panel[0] and y >= panel[1] and x+w <= panel[0]+panel[2] and
                y+h <= panel[1]+panel[3], f"Outside panel: {key}")
        require(result["hits"][key], f"Pointer blocked: {key}")
        for other, (u, v, a, b) in controls.items():
            if key < other:
                overlap = min(x+w, u+a)-max(x, u), min(y+h, v+b)-max(y, v)
                require(min(overlap) <= .01, f"Overlap: {key}, {other}")
    require([d["target"] for d in result["drags"]] == [35, 50, 75, 100], "Incomplete drags")
    for drag in result["drags"]:
        steps = drag["steps"]
        require(len(steps) == 10 and len(set(steps)) >= 3 and
                all(value in range(35, 101) for value in steps) and
                steps == sorted(steps, reverse=drag["from"] > drag["to"]), "Non-monotonic drag")
        require(drag["value"] == drag["target"] and drag["label"] == str(drag["target"])+"%",
                f"Drag mismatch: {drag}")
        require(drag["writes"] == 1 and drag["events"] == ["settings-scale-commit"], "Bad release")
    require(result["memoryWrites"] == 7 and result["totalWrites"] == 10, "Unexpected preference writes")
    outside = result["outside"]
    require(outside["afterBlur"] == 35 and outside["onRelease"] == (35 if outside["releaseEvents"] else 96),
            "Incorrect outside-release or blur behavior")


def prepare_preview(installation, build, output):
    require(output.absolute() == output.resolve() and output.parent.parent == ENGINE / "build/runs"
            and (output.parent / "budget.json").is_file(), "Use a fresh managed run child")
    require(not output.exists(), "Probe output exists")
    output.mkdir()
    index = installation / "installation.json"
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    checked(index, load(receipt)["installationSHA256"])
    installed = load(index)
    root = Path(installed["root"])
    session = root / "session"
    room = session / ("room-" + installed["project"])
    assets = room / "assets"
    fonts = session / "resources/assets_public/fonts"
    font = fonts / "LatoLatin-Regular.ttf"
    entry, rml, script = room / "project.azureproject", assets / "timer.rml", assets / "display.lua"
    files = [entry, rml, script, font, fonts / "NotoSansCJKsc-Regular.otf"]
    for name in ("rmlui.dll", "lua.dll"):
        dll = session / "runtime/bin" / name
        files.append(dll)
        checked(build / name, sha(dll))
    for path in files:
        checked(path, installed["files"][path.relative_to(root).as_posix()])
    project, document, controller = assemble_preview(load(entry), rml.read_text(encoding="utf8"),
                                                      script.read_text(encoding="utf8"))
    for name in re.findall(r'@font-face [^\n]*?src: "([^"]+)"', document):
        src = assets / name
        checked(src, installed["files"][src.relative_to(root).as_posix()])
        relative = Path(os.path.relpath(src, output)).as_posix()
        document = document.replace(f'src: "{name}"', f'src: "{relative}"')
    (output / "preview.rml").write_text(document, encoding="utf8")
    return project, controller, font


def probe(installation, build, output):
    project, controller, font = prepare_preview(installation, build, output)
    (output / "preview.lua").write_text(controller + "\n" + BRIDGE, encoding="utf8")
    env = dict(os.environ, TEMP=str(output), TMP=str(output))
    compile_probe(build, output, env)
    env["PATH"] = str(build) + os.pathsep + env["PATH"]
    inputs = [SOURCE, Path(__file__), Path(__file__).with_name("room_graphics_options.py"),
              build / "AzureRuntime.lib", build / "rmlui.dll", build / "lua.dll",
              output / "probe.exe", output / "preview.lua", output / "preview.rml"]
    report = dict(inputs={p.name: sha(p) for p in inputs}, gpu=False, storage="memory", layouts={})
    for width, height, density in [(1280, 720, 1), (1920, 1080, 1), (1280, 720, 1.5), (1920, 1080, 1.5)]:
        key = f"{width}x{height}-{density}"
        with (output / (key + ".log")).open("wb") as err:
            proc = subprocess.run([str(output / "probe.exe"), str(font), str(width), str(height), str(density)],
                                  cwd=output, env=env, stdout=subprocess.PIPE, stderr=err, timeout=12)
        result = json.loads(proc.stdout)
        report["layouts"][key] = result
        try:
            check_layout(result, width, height)
            require(all(action in project["runtime"]["input"] for click in result["clicks"]
                        for action in click["events"]), "Unregistered action")
            proc.check_returncode()
        except (ValueError, subprocess.CalledProcessError) as error:
            result["failure"] = str(error)
    report["passed"] = all("failure" not in item for item in report["layouts"].values())
    (output / "result.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    require(report["passed"], "Layout or interaction failure")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installation", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    probe(args.installation.resolve(), args.build.resolve(), args.output.absolute())

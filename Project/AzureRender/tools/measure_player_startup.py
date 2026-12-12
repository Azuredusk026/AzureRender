"""Measure one fresh Player process using its validation endpoint and a reversible UI action.

The JSON specification names the executable, project, resource root, small profile
seed, expected level, toggle control and two alternating persisted values.
The supplied profile is never opened by the Player. No shared caches are evicted.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import time

from run_playable_long_run import NativeWindow
from save_snapshot import read_save_bytes
from test_validation_protocol import exchange
from validation_endpoint import wait_for_endpoint


def dump(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf8")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def parse_log(lines, epoch_ms):
    """Keep repeated preparations separate. Progress rows are cumulative per pass."""
    events, passes = [], []
    for line in lines:
        match = re.match(r"^\[(\d+)\].*?\[code=\d+\] (.+)$", line)
        if not match:
            continue
        at = round(int(match[1]) - epoch_ms, 3)
        message = match[2]
        if message.startswith(("Starting ", "Completed ", "Level committed:", "Scene load ", "Pipeline cache ")):
            events.append({"ms": at, "message": message})
        stage = re.match(r"Scene load (.+?): ([\d.]+) ms", message)
        if stage and stage[1] == "CPU preparation":
            passes.append({"cpuCompleteMs": at})
        if not passes:
            continue
        if stage:
            passes[-1][stage[1]] = float(stage[2])
        if message.startswith(("Scene material progress:", "Scene load CPU preparation:")):
            for key, value in re.findall(r"(\w+)=([\d.]+)", message):
                passes[-1][key] = float(value) if "." in value else int(value)
    return {"events": events, "preparations": passes}


def payload(path):
    return json.loads(read_save_bytes(path))["payload"]


def measure(spec, out, width, height):
    player, project, resources, seed = (
        Path(spec[key]).resolve(strict=True) for key in ("player", "project", "resources", "seed"))
    out = out.resolve()
    if out.is_relative_to(seed) or out.is_relative_to(resources) or out.is_relative_to(project.parent):
        raise ValueError("Use a fresh, independent output folder")
    out.mkdir()
    profile = out / "profile"
    shutil.copytree(seed, profile, ignore=shutil.ignore_patterns("*.lock"))
    slot, = profile.glob("project-*/save-" + spec["slot"] + ".json")
    original = payload(slot)
    if original != spec["original"] or original == spec["alternate"]:
        raise ValueError("Expected a reversible toggle and a matching profile")
    hashes = {str(p.relative_to(profile)): sha(p) for p in profile.rglob("*.json")}
    endpoint = out / "endpoint.json"
    token = secrets.token_hex(32)
    env = dict(os.environ, AZURE_STARTUP_TOKEN=token, AZURERENDER_RESOURCE_ROOT=str(resources),
               PATH=str(spec.get("runtimeBin", player.parent)) + os.pathsep + os.environ["PATH"])
    args = [str(player), "--project", str(project), "--resource-root", str(resources),
            "--save-root", str(profile), "--width", str(width), "--height", str(height),
            "--validation-token-env", "AZURE_STARTUP_TOKEN", "--validation-endpoint", str(endpoint),
            *spec["args"]]
    result = {"argv": args, "playerSHA256": sha(player), "projectSHA256": sha(project),
              "interaction": {key: spec[key] for key in ("toggle", "slot", "original", "alternate")},
              "profileSHA256": hashes, "states": [], "clicks": [], "queryTimeouts": 0}
    dump(out / "parameters.json", result)
    with (out / "stdout.log").open("wb") as stdout, (out / "stderr.log").open("wb") as stderr:
        now = time.perf_counter
        epoch = time.time_ns() / 1e6
        start = now()

        def elapsed():
            return round((now() - start) * 1000, 3)

        proc = subprocess.Popen(args, cwd=out, env=env, stdout=stdout, stderr=stderr)
        window = NativeWindow(proc.pid)
        result.update(pid=proc.pid, startEpochMs=epoch, spawnedMs=elapsed())
        try:
            address = wait_for_endpoint(endpoint, proc, 90)
            result["endpointMs"] = elapsed()

            def call(op, **params):
                response = exchange(address, token, dict(op=op, **params))
                if not response["passed"]:
                    if op == "query" and response.get("code") == "Timeout":
                        raise TimeoutError(response["message"])
                    raise RuntimeError(response)
                return response["value"]

            def query(name):
                return json.loads(call("query", name=name))

            def state():
                current = query("game.state")
                if current["scriptErrors"] or current["presentationErrors"]:
                    raise RuntimeError("Player reported a script or presentation error")
                return current

            while proc.poll() is None and now() - start < 119:
                try:
                    current = state()
                except (TimeoutError, ConnectionError):
                    result["queryTimeouts"] += 1
                    continue
                stamp = {"ms": elapsed(), "frame": current["frame"], "level": current["levelReference"],
                         "loading": current["loading"]}
                if not result["states"] or any(stamp[k] != result["states"][-1][k] for k in ("level", "loading")):
                    result["states"].append(stamp)
                if stamp["level"] == spec["level"] and not stamp["loading"]:
                    result["ready"] = stamp
                    break
            else:
                raise TimeoutError("No interactive scene observed")

            for index in range(10):
                expected = spec["alternate"] if index % 2 == 0 else original
                before = elapsed()
                reply = call("input", domain="game-ui", event={"action": "click", "target": spec["toggle"]})
                acknowledged = elapsed()
                if reply.get("clicked") != spec["toggle"]:
                    raise RuntimeError("Click target mismatch")
                while True:
                    try:
                        if payload(slot) == expected:
                            break
                    except OSError as error:
                        if not isinstance(error, FileNotFoundError) and getattr(error, "winerror", None) not in (5, 32, 33):
                            raise
                    if elapsed() - before > 2000:
                        raise TimeoutError("Click did not produce the required saved value")
                    time.sleep(.001)
                saved = elapsed()
                observed = state()
                if observed["loading"] or observed["levelReference"] != spec["level"]:
                    raise RuntimeError("Unexpected scene transition")
                result["clicks"].append({"startMs": before, "ackMs": acknowledged,
                                         "savedMs": saved, "stateFrame": observed["frame"],
                                         "ackLatencyMs": round(acknowledged - before, 3),
                                         "persistLatencyMs": round(saved - before, 3)})
                if index == 0:
                    result["sampling"] = query("render.sampling")["outputExtent"]
                    result["pacing"] = query("engine.framePacing")
                    result["surface"] = query("window.surfacePresentation")
                    if not window.find() or window.extent() != [width, height] or result["sampling"] != [width, height]:
                        raise RuntimeError("Native client and render extent must match")
                    if result["pacing"]["maximumRate"] != spec["fps"] or result["surface"]["vsync"] != spec["vsync"]:
                        raise RuntimeError("Unexpected pacing or surface settings")
                call("wait-frames", frames=5)
            result["completedMs"] = elapsed()
            window.close()
            if proc.wait(timeout=15) != 0 or payload(slot) != original:
                raise RuntimeError("Player shutdown or restored value failed")
            result["exitMs"] = elapsed()
            result["cleanExit"] = True
        except Exception as error:
            result["failure"] = str(error)
            raise
        finally:
            if proc.poll() is None:
                if window.find():
                    window.close()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            log = (out / "stderr.log").read_text(encoding="utf8", errors="replace")
            result.update(parse_log(log.splitlines(), epoch))
            dump(out / "result.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("spec", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("width", type=int)
    parser.add_argument("height", type=int)
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    report = measure(json.loads(args.spec.read_bytes()), args.output, args.width, args.height)
    print(report["pid"], report["ready"], report["clicks"][0])

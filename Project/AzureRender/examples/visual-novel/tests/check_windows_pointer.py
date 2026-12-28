"""Windows-only, opt-in replay through the hidden GLFW window of a private Player."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import shutil
import subprocess
import time

import numpy as np
from PIL import Image

from test_replay import SAMPLE, gpu_passes, read, sha, write


WIDTH, HEIGHT, FRAMES = 960, 540, 292
PHOTOS = dict(ready=37, held=59, quiet=103, again=181, active=205, lit=268)


def require(ok, info):
    if not ok:
        raise RuntimeError(str(info))


def package_inputs(folder):
    launch = read(folder/"game-launch.json")
    player, project, resources = [(folder/launch[k]).resolve() for k in ("player", "project", "resources")]
    require(all(p.is_relative_to(folder) for p in (player, project, resources)), "Unexpected package paths")
    require(player.name == "AzurePlayer.exe", player)
    files = {entry["path"]: entry["sha256"] for entry in read(folder/"game_manifest.json")["files"]}
    for path in (player, project, project.parent/"assets/story.azluadata"):
        require(sha(path) == files[path.relative_to(folder).as_posix()], path)
    return player, project, resources


def points(project, created):
    # Independent expected centers in the 640 x 360 sample after its 80 px pan.
    story = read(project.parent/"assets/story.azluadata")["value"]
    rows = {item["id"]: item for item in story["hotspots"]}

    def center(name, node):
        row = rows[name]
        require((row["source"], row["node"], row["layer"]) == ("pan", node, "beacon"), row)
        x, y, w, h = row["rect"]
        pt = round((x + w/2 - 80)*WIDTH/640), round((y + h/2)*HEIGHT/360)
        require(9 <= pt[0] < WIDTH-9 and 9 <= pt[1] < HEIGHT-9, pt)
        return pt

    first = center(created or "inspect-beacon", "quiet")
    second = center("light-beacon", "signal")
    if created:
        x, y, w, h = rows["inspect-beacon"]["rect"]
        require(not (x <= first[0]*640/WIDTH+80 < x+w and y <= first[1]*360/HEIGHT < y+h),
                "Expected a separate region drawn in the viewport")
    return first, second


def win32_replay(process, work, deadline, first, second):
    # The foreground window and desktop pointer must stay untouched. Translate
    # the private window's origin so GLFW samples the requested client point.
    u = c.WinDLL("user32", use_last_error=True)

    def proc(name, result, *args):
        f = getattr(u, name)
        f.argtypes, f.restype = args, result
        return f

    def ok(result):
        if not result:
            raise c.WinError(c.get_last_error())

    if hasattr(u, "SetThreadDpiAwarenessContext"):
        proc("SetThreadDpiAwarenessContext", c.c_void_p, c.c_void_p)(-4)
    hw = w.HWND
    callback = c.WINFUNCTYPE(w.BOOL, hw, w.LPARAM)
    enum = proc("EnumWindows", w.BOOL, callback, w.LPARAM)
    get_pid = proc("GetWindowThreadProcessId", w.DWORD, hw, c.POINTER(w.DWORD))
    client = proc("GetClientRect", w.BOOL, hw, c.POINTER(w.RECT))
    window = proc("GetWindowRect", w.BOOL, hw, c.POINTER(w.RECT))
    visible = proc("IsWindowVisible", w.BOOL, hw)
    cursor = proc("GetCursorPos", w.BOOL, c.POINTER(w.POINT))
    to_client = proc("ScreenToClient", w.BOOL, hw, c.POINTER(w.POINT))
    position = proc("SetWindowPos", w.BOOL, hw, hw, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT)
    send = proc("SendMessageTimeoutW", c.c_ssize_t, hw, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT,
                c.POINTER(c.c_size_t))

    def owned(handle):
        pid = w.DWORD()
        get_pid(handle, c.byref(pid))
        return pid.value == process.pid and process.poll() is None and not visible(handle)

    matches = []

    @callback
    def collect(handle, _):
        rect = w.RECT()
        if owned(handle) and client(handle, c.byref(rect)) and (rect.right, rect.bottom) == (WIDTH, HEIGHT):
            matches.append(handle)
        return True

    def frame():
        return max((int(path.stem[-6:]) for path in (work/"raw").glob("frame_*.png")), default=-1)

    def wait(index):
        while frame() < index:
            require(process.poll() is None and time.monotonic() < deadline, ("Frame timeout", frame(), index))
            time.sleep(.009)

    wait(7)
    ok(enum(collect, 0))
    require(len(matches) == 1, ("Expected one hidden Player window", len(matches)))
    handle = matches[0]

    def mouse():
        point = w.POINT()
        ok(cursor(c.byref(point)))
        ok(to_client(handle, c.byref(point)))
        return point.x, point.y

    alignment = []

    def aim(point):
        # SetWindowPos can trigger a DPI or non-client geometry update before
        # the next frame. Measure the resulting client coordinates again.
        # Only correct the position of this hidden child process's window.
        entry = dict(target=point, observations=[])
        alignment.append(entry)
        for attempt in range(6):
            require(owned(handle), "Player window changed")
            rect, bounds = w.RECT(), w.RECT()
            ok(window(handle, c.byref(rect)))
            ok(client(handle, c.byref(bounds)))
            x, y = mouse()
            size = bounds.right, bounds.bottom
            entry["observations"].append(dict(client=(x, y), size=size))
            require(size == (WIDTH, HEIGHT), ("Client size changed", entry))
            if (x, y) == point:
                break
            # SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER
            ok(position(handle, None, rect.left+x-point[0], rect.top+y-point[1], 0, 0, 0x215))
            time.sleep(.005)
        entry["actual"] = mouse()
        write(work/"alignment.json", alignment)
        require(entry["actual"] == point, ("Client coordinates changed while aiming", entry))

    events = []

    def edge(index, point, down):
        wait(index-3)
        aim(point)
        wait(index)
        require(owned(handle), "Player window changed")
        if mouse() != point:
            aim(point)
        reply = c.c_size_t()
        ok(send(handle, 0x0201 if down else 0x0202, int(down), point[0] | point[1] << 16,
                2, 2000, c.byref(reply)))
        mark, actual = frame(), mouse()
        events.append(dict(name="WM_LBUTTONDOWN" if down else "WM_LBUTTONUP", lastWritten=mark, client=actual))
        write(work/"messages.json", events)
        require(actual == point, "Client coordinates changed during a mouse message")

    for press, release, point in ((44, 62, first), (108, 119, (140, 522)),
                                  (133, 145, (43, 522)), (190, 208, second)):
        edge(press, point, True)
        edge(release, point, False)
    return events


def verify(work, program, project, packaged, events, story_hash):
    log = (work/"player.log").read_text(encoding="utf-8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(key in log for key in (
        "[error]", "VUID-", "Validation Error", "[warning][script]")), log[-1200:])
    runtime, timing = read(work/"runtime.json"), read(work/"timing.json")
    require(timing["samples"] == FRAMES and len(list((work/"raw").glob("frame_*.png"))) == FRAMES, "Frames")
    require(runtime["activeScripts"] == 1 and runtime["audioStarts"] >= 2, "Story or audio missing")
    require(not runtime["scriptErrors"] and not runtime["presentationErrors"] and runtime["uiDrawCalls"] > 0,
            "Presentation failure")
    story = read(project.parent/"assets/story.azluadata")["value"]
    states = []
    for suffix, node, number, lit in (("", "quiet", 1, False), ("-auto", "signal", 2, True)):
        slot, = (work/"profile").glob("*/save-"+story["saveSlot"]+suffix+".json")
        data = read(slot)["payload"]
        require(data[3] == node and data[8] == "pan" and dict(data[7]) == dict(clues=number, lit=lit), data)
        states.append(dict(node=node, variables=dict(data[7]), fromNode=data[8], slotSha256=sha(slot)))
    photos = {}
    for name, index in PHOTOS.items():
        with Image.open(work/"raw"/f"frame_{index:06}.png") as image:
            require(image.size == (WIDTH, HEIGHT), image.size)
            photos[name] = np.asarray(image.convert("RGB"), dtype=np.int16)

    def delta(a, b, event):
        x, y = events[event]["client"]
        return float(np.abs(photos[a]-photos[b])[y-9:y+9, x-9:x+9].mean())

    require(story_hash == sha(project.parent/"assets/story.azluadata"), "Changed story")
    diff = [delta("held", "ready", 0), delta("active", "again", 6)]
    require(min(diff) > 3, diff)
    summary = dict(playerSha256=sha(program), storySha256=story_hash, device=timing["gpu"],
                   frames=FRAMES, packaged=packaged,
                   validationScript=False, window="GLFW / Win32", size=[WIDTH, HEIGHT], messages=events,
                   states=states, liveBuffers=0, liveImages=0, audioStarts=runtime["audioStarts"],
                   pressedDelta=diff, samples=PHOTOS, gpu=gpu_passes(work))
    write(work/"summary.json", summary)
    print(summary, flush=True)


def run(args):
    require(os.name == "nt" and os.getenv("AZURE_DISPATCH_SERIAL") == "1",
            "Run this optional Windows capture through dispatch.py")
    work = args.output.resolve()
    work.mkdir(parents=True)
    raw = work/"raw"
    raw.mkdir()
    if args.package:
        require(not args.project and not args.created, "Use --executable for an editor-authored project")
        folder = args.package.resolve()
        program, project, resources = package_inputs(folder)
    else:
        folder = resources = work
        program = args.executable.resolve()
        project = work/"project.azureproject"
        source = args.project.resolve() if args.project else SAMPLE/project.name
        shutil.copyfile(source, project)
        for asset in ("assets", "config"):
            shutil.copytree(source.parent/asset, work/asset, ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
    targets = points(project, args.created)
    story_hash = sha(project.parent/"assets/story.azluadata")
    cmd = [program, "--project", project, "--resource-root", resources, "--save-root", work/"profile",
           "--width", str(WIDTH), "--height", str(HEIGHT), "--game-ui-scale", "1", "--fixed-frame-step",
           "--capture-fps", "30", "--capture-frames", str(FRAMES), "--capture-dir", raw,
           "--runtime-report", work/"runtime.json", "--gpu-pass-timing", "--gpu-timing-output", work/"timing.json"]
    write(work/"command.json", list(map(str, cmd)))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    deadline = time.monotonic()+112
    with (work/"player.log").open("wb") as stream:
        process = subprocess.Popen(cmd, cwd=folder, stdout=stream, stderr=subprocess.STDOUT,
                                   startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            events = win32_replay(process, work, deadline, *targets)
            require(process.wait(timeout=max(1, deadline-time.monotonic())) == 0, "Player exited with an error")
        finally:
            if process.poll() is None:
                try:
                    process.wait(timeout=13)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=4)
    verify(work, program, project, bool(args.package), events, story_hash)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--executable", type=Path)
    source.add_argument("--package", type=Path)
    parser.add_argument("--project", type=Path, help="Use the project written by check_hotspots.py")
    parser.add_argument("--created", help="Click this newly drawn region before returning to the lamp")
    parser.add_argument("--output", type=Path, required=True)
    run(parser.parse_args())

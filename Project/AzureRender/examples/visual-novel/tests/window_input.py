"""Send a timed pointer sequence to the hidden window of a test-owned Player."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import time

from test_replay import read, sha, write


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


def win32_replay(process, work, deadline, extent, gestures):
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
        if owned(handle) and client(handle, c.byref(rect)) and (rect.right, rect.bottom) == extent:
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
            require(size == extent, ("Client size changed", entry))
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

    for press, release, point in gestures:
        edge(press, point, True)
        edge(release, point, False)
    return events


def capture_player(program, project, resources, work, extent, frames, gestures, *, packaged=False):
    require(os.name == "nt" and os.getenv("AZURE_DISPATCH_SERIAL") == "1", "Expected managed Windows capture")
    width, height = extent
    last = 7
    for press, release, (x, y) in gestures:
        require(last + 3 < press < release < frames and 0 <= x < width and 0 <= y < height,
                ("Invalid input sequence", press, release, x, y))
        last = release
    raw = work/"raw"
    raw.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("AZURERENDER_")}
    if packaged:
        env["PATH"] = str(Path(os.environ["SystemRoot"])/"System32")
    cmd = [program, "--project", project, "--resource-root", resources, "--save-root", work/"profile",
           "--width", str(width), "--height", str(height), "--game-ui-scale", "1", "--fixed-frame-step",
           "--capture-fps", "30", "--capture-frames", str(frames), "--capture-dir", raw,
           "--runtime-report", work/"runtime.json", "--gpu-pass-timing", "--gpu-timing-output", work/"timing.json"]
    write(work/"command.json", list(map(str, cmd)))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    deadline = time.monotonic()+112
    with (work/"player.log").open("wb") as stream:
        process = subprocess.Popen(cmd, cwd=work, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                   startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            events = win32_replay(process, work, deadline, extent, gestures)
            require(process.wait(timeout=max(1, deadline-time.monotonic())) == 0, "Player exited with an error")
        finally:
            if process.poll() is None:
                try:
                    process.wait(timeout=13)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=4)
    return events

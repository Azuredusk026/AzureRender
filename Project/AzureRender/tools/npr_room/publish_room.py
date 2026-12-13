"""Verify the local Room candidate, import a capture, then publish or roll back a reviewed set."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

from .catalog_storage import publish_directory
from .launch_room_bundle import launch_command, linked_media, local_path, prepare, sha
from .repack_recording import RUNTIME, repack, verify_source

MOVIE = "demos/02_congyin_room_1to1.mp4"
REPORT = "demos/02_congyin_room_1to1_report.md"
LINK = "Room.lnk"
FILES = (MOVIE, REPORT, LINK)
STILLS = {"demos/02_congyin_room_frames.jpg": "frames.jpg", "demos/02_congyin_room_hud.png": "hud.png"}


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    with path.open("x", encoding="utf8") as stream:
        json.dump(data, stream, indent=2)


def exact(root, path):
    target = root / local_path(path)
    require(target.resolve() == target and target.is_relative_to(root), f"Redirected file: {path}")
    return target


def verify_tree(folder, items):
    found = {p.relative_to(folder).as_posix() for p in (folder / "assets").rglob("*") if p.is_file()}
    require(found == set(items), "Project inventory mismatch")
    for name, digest in items.items():
        require(sha(exact(folder, name)) == digest, f"Asset mismatch: {name}")


def validate(candidate, bundle, installed=False):
    spec = read(candidate / "combo.json")
    session = bundle / "session"
    manifest = bundle / "room-private-lock.json"
    room = candidate / "room"
    require(session.is_dir(), "An existing verified runtime is required")
    package = prepare(manifest, session)
    if installed:
        command = launch_command(package, session, 720, spec["playerSHA256"], spec["projectLockSHA256"])
        room = Path(command[2]).parent
    index = room / ".project-lock.json"
    lock = read(index)
    require(sha(manifest) == spec["manifestSHA256"] == lock["manifestSHA256"], "Bundle mismatch")
    require(sha(index) == spec["projectLockSHA256"] and lock["schemaVersion"] == 1, "Lock mismatch")
    require(sha(room / "project.azureproject") == lock["projectSHA256"], "Entry mismatch")
    require(sha(room / "assets/room.azurelevel") == spec["levelSHA256"], "Level mismatch")
    inventory = {}
    resources = {}
    for record in package["files"]:
        path = record["target"]
        if path.startswith("room/assets/"):
            inventory[path[5:]] = record["sha256"]
        elif path.startswith("resources/"):
            require(sha(exact(session, path)) == record["sha256"], f"Resource mismatch: {path}")
            resources[path] = record["sha256"]
    require(resources and hashlib.sha256(json.dumps(resources, sort_keys=True).encode()).hexdigest()
            == spec["resourceDigest"], "Resource digest mismatch")
    inventory.update(lock["files"])
    require(len(inventory) == spec["assetCount"] and inventory == read(candidate / "inventory.json"),
            "Incomplete asset inventory")
    require(hashlib.sha256(json.dumps(inventory, sort_keys=True).encode()).hexdigest() == spec["assetDigest"],
            "Inventory digest mismatch")
    verify_tree(room, inventory)
    if not installed:
        require(sha(candidate / "runtime/bin/AzurePlayer.exe") == spec["playerSHA256"], "Player mismatch")
    roots = (session,) if installed else (session, candidate)
    for base in roots:
        found = {p.name.casefold() for p in (base / "runtime/bin").iterdir() if p.suffix.lower() == ".dll"}
        require(found == {k.casefold() for k in spec["dlls"]}, "Unverified runtime library")
    for path, digest in {"share/AzureRender/runtime-build.json": spec["markerSHA256"],
                         **{"bin/" + k: v for k, v in spec["dlls"].items()}}.items():
        for base in roots:
            require(sha(exact(base / "runtime", path)) == digest, f"ABI mismatch: {path}")
    return spec, package, inventory


def startup(candidate, spec, mode):
    folder = candidate / mode
    native = read(folder / "native.json")
    row = read(folder / "result.json")
    require(native["protected"] and bool(native["cache"]) == (mode == "warm"), "Save or cache mismatch")
    require(row["playerSHA256"] == spec["playerSHA256"] and row["projectSHA256"] ==
            sha(candidate / "room/project.azureproject"), "Probe input mismatch")
    require(Path(row["argv"][2]) == candidate / "room/project.azureproject" and
            Path(row["argv"][6]) == folder / "profile", "Probe path mismatch")
    require(row["sampling"] == [1280, 720] and row["pacing"]["focused"] and
            row["pacing"]["maximumRate"] == 60 and not row["surface"]["vsync"], "Foreground 60 required")
    require(row["cleanExit"] and len(row["clicks"]) == 10 and not row["ready"]["loading"] and
            row["ready"]["level"] == "assets:/room.azurelevel", "Incomplete interaction")
    events = native["events"]
    require(events and events[0]["pid"] == row["pid"], "Unexpected foreground PID")
    for ms in [row["ready"]["ms"]] + [c["startMs"] for c in row["clicks"]]:
        prior = [e for e in events if e["epochMs"] <= row["startEpochMs"] + ms]
        require(prior and prior[-1]["active"], "Native foreground missing")
    ready = native["preflightMs"] + row["ready"]["ms"]
    ack = native["preflightMs"] + row["clicks"][0]["ackMs"]
    require(0 < ready <= ack <= 25000, "Startup budget exceeded")
    entry = read(folder / "entry.json")
    require(entry["passed"] and all(sha(folder / k) == entry["hashes"][k]
            for k in ("native.json", "result.json", "stdout.log", "stderr.log")), "Startup proof changed")


def import_movie(spec, source, capture, output):
    require(source.is_file() and capture.is_file(), "Missing local recording")
    verify_source(source, read(capture), spec)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        root = Path(work)
        write(root / "runtime.json", {k: spec[k] for k in RUNTIME})
        receipt = repack(source, capture, root / "runtime.json", root / "review")
        require(receipt["output"]["extent"] in ([1280, 720], [1920, 1080])
                and 30 <= receipt["output"]["seconds"] <= 60, "Movie delivery format mismatch")
        shutil.copyfile(capture, root / "review/capture.json")
        verify_source(source, read(root / "review/capture.json"), spec)
        publish_directory(root / "review", output)
    return receipt


def install(candidate, bundle, spec, package, inventory):
    session = bundle / "session"
    project = exact(session, package["project"]).parent
    target = project.with_name(project.name + "-" + spec["projectLockSHA256"])
    player = exact(session, package["player"])
    exe = player.with_name(player.stem + "-" + spec["playerSHA256"] + player.suffix)
    require(target.resolve() == target and exe.resolve() == exe, "Redirected version")
    with tempfile.TemporaryDirectory(dir=bundle) as temp:
        if not target.exists():
            staged = Path(temp) / "room"
            staged.mkdir()
            for name in (*inventory, "project.azureproject", ".project-lock.json"):
                src = exact(candidate / "room", name)
                out = exact(staged, name)
                out.parent.mkdir(parents=True, exist_ok=True)
                if linked_media(Path("room") / name):
                    os.link(src, out)
                else:
                    shutil.copy2(src, out)
            verify_tree(staged, inventory)
            publish_directory(staged, target)
        if not exe.exists():
            staged_player = Path(temp) / "player.exe"
            shutil.copy2(candidate / "runtime/bin/AzurePlayer.exe", staged_player)
            require(sha(staged_player) == spec["playerSHA256"], "Player changed while staging")
            os.link(staged_player, exe)
    verify_tree(target, inventory)
    command = launch_command(package, session, 720, spec["playerSHA256"], spec["projectLockSHA256"])
    require(Path(command[6]) == exact(session, package["profile"]), "Save root changed")
    return command


def cache_identity(cache, device, profile, expected):
    """Check the native AZVKPC01 envelope and the Vulkan header before installation."""
    require(cache.is_file() and not cache.is_symlink() and 84 <= cache.stat().st_size <= 128 * 1024**2,
            "Invalid pipeline file")
    require(sha(cache) == expected, "Pipeline bytes changed")
    with cache.open("rb") as stream:
        header = stream.read(84)
    magic, vendor, hardware, driver, uuid, length, _ = struct.unpack_from("<8sIII16sQQ", header)
    require(magic == b"AZVKPC01" and length == cache.stat().st_size - 52, "Bad cache envelope")
    require([vendor, hardware, driver] == [device[k] for k in ("vendor_id", "device_id", "driver_version")],
            "GPU or driver mismatch")
    require(struct.unpack_from("<IIII16s", header, 52) == (32, 1, vendor, hardware, uuid),
            "Vulkan cache identity mismatch")
    name = f"vk1-{vendor:x}-{hardware:x}-{driver:x}-{uuid.hex()}-{profile:016x}.azpc"
    require(cache.name == name, "Shader profile or UUID mismatch")
    return name


def install_seed(project, cache, receipt, spec, device):
    """Install only an independently verified pipeline cache in a fresh project."""
    for key in (*RUNTIME, "manifestSHA256", "assetDigest", "resourceDigest", "markerSHA256", "dlls"):
        require(receipt[key] == spec[key], f"Prewarm provenance mismatch: {key}")
    require(project.resolve() == project and sha(project / ".project-lock.json") == spec["projectLockSHA256"] and
            sha(project / "assets/room.azurelevel") == spec["levelSHA256"], "Wrong target project")
    require(receipt["device"] == device, "Device identity changed")
    filename = cache_identity(cache, device, receipt["profile"], receipt["sha256"])
    directory = exact(project, ".azure")
    require(not directory.exists(), "Existing project cache is protected")
    with tempfile.TemporaryDirectory(dir=project) as temp:
        stage = Path(temp) / ".azure"
        output = stage / "cache/vulkan" / filename
        output.parent.mkdir(parents=True)
        shutil.copyfile(cache, output)
        require(sha(output) == receipt["sha256"], "Staged pipeline file changed")
        write(stage / "installation.json", receipt)
        publish_directory(stage, directory)
    return directory / "cache/vulkan" / filename


def undo_seed(project, receipt):
    # Refuse rollback after any runtime use, including a retained cache with a pool lock.
    directory = exact(project, ".azure")
    marker = exact(directory, "installation.json")
    require(read(marker) == receipt, "Different installation receipt")
    cache, = directory.glob("cache/vulkan/*.azpc")
    require(cache.resolve() == cache and sha(cache) == receipt["sha256"] and
            set(directory.rglob("*")) == {marker, cache, cache.parent, cache.parent.parent},
            "Installed cache has already been used")
    cache.unlink()
    marker.unlink()
    cache.parent.rmdir()
    cache.parent.parent.rmdir()
    directory.rmdir()


def shortcut(bundle, spec, path):
    target = exact(bundle, "Launch Room.cmd")
    require(target.is_file() and not path.exists(), "Unexpected launch path")
    args = "--height 720 --player-sha256 {} --project-lock-sha256 {}".format(
        spec["playerSHA256"], spec["projectLockSHA256"])
    env = dict(os.environ, ROOM_LNK=str(path), ROOM_CMD=str(target), ROOM_CWD=str(bundle), ROOM_ARGS=args)
    script = """
    $ErrorActionPreference='Stop'
    $w=New-Object -ComObject WScript.Shell
    $l=$w.CreateShortcut($env:ROOM_LNK)
    $l.TargetPath=$env:ROOM_CMD
    $l.WorkingDirectory=$env:ROOM_CWD
    $l.Arguments=$env:ROOM_ARGS
    $l.Save()
    $r=$w.CreateShortcut($env:ROOM_LNK)
    if ($r.TargetPath -ne $env:ROOM_CMD -or $r.WorkingDirectory -ne $env:ROOM_CWD -or
        $r.Arguments -cne $env:ROOM_ARGS) {throw 'Shortcut verification failed'}
    """
    subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                   env=env, check=True, timeout=15)


def hashes(folder, names=FILES):
    return {name: sha(exact(folder, name)) for name in names}


def exchange(live, archive, restore=False):
    record = read(archive / "versions.json")
    first, last = ("new", "old") if restore else ("old", "new")
    require(record["live"] == str(live), "Wrong launch directory")
    names = (MOVIE, *STILLS, REPORT, LINK) if record.get("stills") else FILES
    for version in (first, last):
        require(hashes(archive / version, names) == record[version], "Backup or candidate changed")
    current = hashes(live, names)
    for key in names:
        allowed = {record[first][key]}
        if restore:
            allowed.add(record[last][key])
        require(current[key] in allowed, f"Concurrent change: {key}")

    def replace(name, expected, version):
        dest = exact(live, name)
        with tempfile.TemporaryDirectory(dir=archive) as temp:
            stage = Path(temp) / dest.name
            shutil.copyfile(archive / version / name, stage)
            require(sha(stage) == record[version][name] and sha(dest) == expected, "Concurrent change")
            os.replace(stage, dest)

    changed = []
    try:
        for key in names:
            if current[key] != record[last][key]:
                replace(key, current[key], last)
                changed.append(key)
        require(hashes(live, names) == record[last], "Final verification failed")
    except BaseException:
        for key in reversed(changed):
            replace(key, record[last][key], first)
        raise


def release_entry(candidate, bundle, live, archive, report, approved_lock, approved_player):
    """Activate a reviewed visual version independently of the video and performance gates."""
    spec, package, inventory = validate(candidate, bundle)
    require(spec["projectLockSHA256"] == approved_lock and spec["playerSHA256"] == approved_player,
            "Visual approval does not cover these inputs")
    require(Path(package["defaultSession"]).resolve() == bundle / "session", "Wrong default session")
    require(not archive.exists(), "Use a new rollback directory")
    baseline = hashes(live)
    require(baseline[LINK] == spec["originalShortcutSHA256"] and baseline[MOVIE] == spec["movieSHA256"],
            "Unexpected existing release")
    require(approved_lock in report.read_text(encoding="utf8") and
            approved_player in report.read_text(encoding="utf8"), "Report must identify the approved inputs")
    with tempfile.TemporaryDirectory(dir=archive.parent) as temp:
        root = Path(temp) / "entry"
        for version in ("old", "new"):
            (root / version / "demos").mkdir(parents=True)
        for name in FILES:
            shutil.copy2(exact(live, name), root / "old" / name)
        require(hashes(root / "old") == baseline, "Original files changed")
        os.link(root / "old" / MOVIE, root / "new" / MOVIE)
        command = install(candidate, bundle, spec, package, inventory)
        shortcut(bundle, spec, root / "new" / LINK)
        details = report.read_text(encoding="utf8").replace("{shortcutSHA256}", sha(root / "new" / LINK))
        (root / "new" / REPORT).write_text(details, encoding="utf8")
        write(root / "versions.json", dict(old=baseline, new=hashes(root / "new"), live=str(live),
              command=command, approvedLock=approved_lock, approvedPlayer=approved_player,
              launcherSHA256=sha(bundle / "Launch Room.cmd"), performance="separate", movie="retained"))
        publish_directory(root, archive)
    exchange(live, archive)


def publish(candidate, bundle, live, archive, review, approval, *, media_only=False):
    spec, package, inventory = validate(candidate, bundle)
    if media_only:
        prior = read(candidate / "entry-verified.json")
        require(prior["active"] == hashes(live) and prior["approved"] == spec["projectLockSHA256"],
                "Live entry does not match reviewed build")
        require(prior["command"] == launch_command(package, bundle / "session", 720,
                spec["playerSHA256"], spec["projectLockSHA256"]), "Installed command changed")
    else:
        for mode in ("cold", "warm"):
            startup(candidate, spec, mode)
    review_record = read(review / "receipt.json")
    require(all(review_record[k] == spec[k] for k in RUNTIME), "Wrong review version")
    capture = read(review / "capture.json")
    require(capture["sourceSHA256"] == review_record["sourceSHA256"] and
            all(capture[k] == spec[k] for k in RUNTIME), "Wrong capture version")
    movie, report = review / "review.mp4", review / "report.md"
    require(sha(movie) == review_record["outputSHA256"], "Review movie changed")
    stills = {name: sha(review / item) for name, item in STILLS.items() if (review / item).exists()}
    require(not stills or len(stills) == len(STILLS), "Incomplete review images")
    names = (*FILES, *stills)
    expected = {"approved": True, "mediaOnly": media_only, "comboSHA256": sha(candidate / "combo.json"),
                "captureSHA256": sha(review / "capture.json"),
                "reviewSHA256": sha(review / "receipt.json"), "movieSHA256": sha(movie),
                "reportSHA256": sha(report), "launcherSHA256": sha(bundle / "Launch Room.cmd"),
                "current": hashes(live, names)}
    if stills:
        expected["stills"] = stills
    require(read(approval) == expected, "Missing or mismatched visual sign-off")
    require(not archive.exists(), "Use a new rollback directory")
    with tempfile.TemporaryDirectory(dir=archive.parent) as temp:
        root = Path(temp) / "versions"
        for version in ("new", "old"):
            (root / version / "demos").mkdir(parents=True)
        for name in names:
            shutil.copy2(exact(live, name), root / "old" / name)
        require(hashes(root / "old", names) == expected["current"], "Original files changed")
        shutil.copy2(movie, root / "new" / MOVIE)
        shutil.copy2(report, root / "new" / REPORT)
        for key in stills:
            shutil.copy2(review / STILLS[key], root / "new" / key)
        if media_only:
            command = prior["command"]
            shutil.copy2(root / "old" / LINK, root / "new" / LINK)
        else:
            command = install(candidate, bundle, spec, package, inventory)
            shortcut(bundle, spec, root / "new" / LINK)
        new = hashes(root / "new", names)
        require(all(new[key] == value for key, value in stills.items()), "Review image changed")
        require(new[MOVIE] == expected["movieSHA256"] and new[REPORT] == expected["reportSHA256"],
                "Review changed during staging")
        write(root / "versions.json", dict(old=expected["current"], new=new, live=str(live), stills=bool(stills),
                                           command=command, approval=expected))
        publish_directory(root, archive)
    exchange(live, archive)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    for command, names in {"check": "candidate bundle", "import": "candidate bundle source capture review",
                           "entry": "candidate bundle live archive report approved_lock approved_player",
                           "prime": "candidate bundle project cache receipt capabilities",
                           "unprime": "project receipt",
                           "publish": "candidate bundle live archive review approval",
                           "media": "candidate bundle live archive review approval",
                           "rollback": "live archive"}.items():
        sub = commands.add_parser(command)
        for name in names.split():
            sub.add_argument(name, type=str if name.startswith("approved_") else lambda value: Path(value).absolute())
    args = vars(parser.parse_args())
    action = args.pop("action")
    if action == "rollback":
        exchange(**args, restore=True)
    elif action == "unprime":
        undo_seed(args["project"], read(args["receipt"]))
    elif action == "entry":
        release_entry(**args)
    elif action in ("publish", "media"):
        publish(**args, media_only=action == "media")
    else:
        spec, _, inventory = validate(args["candidate"], args["bundle"], installed=action == "prime")
        if action == "prime":
            project = args["project"]
            verify_tree(project, inventory)
            lock = read(project / ".project-lock.json")
            require(sha(project / "project.azureproject") == lock["projectSHA256"], "Project entry changed")
            caps = read(args["capabilities"])
            device = {k: caps[k] for k in ("device_name", "vendor_id", "device_id", "driver_version")}
            install_seed(project, args["cache"], read(args["receipt"]), spec, device)
        if action == "import":
            import_movie(spec, args["source"], args["capture"], args["review"])
        print(json.dumps({k: spec[k] for k in RUNTIME}))


if __name__ == "__main__":
    main()

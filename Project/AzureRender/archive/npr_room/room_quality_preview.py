"""Prepare and launch a private Room quality preview from a verified local installation."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory
from uuid import uuid4

from .room_graphics_live import (ENGINE, ENTRY, LEVEL, MIB, PROJECT, SCRIPT, STARTUP, TRANSITION, UI,
                                 approved, matrix_host, materialize, sha, verify_files)
from .room_graphics_options import checked_initial_tier
from .room_graphics_restart import AA, SAMPLES, TIER, guarded_read, strict_json, tier_restart_layer
from .room_graphics_sampling import save_json
from .room_parity_audit import checked, require

MARKER = Path("runtime/share/AzureRender/runtime-build.json")
RUNS = ENGINE / "build/runs"
CURRENT = ENGINE / "build/current"
RECEIPT = "quality-preview.json"


def local_root(path):
    path = path.absolute()
    require(path.parent == RUNS and "-room-tier-" in path.name and path.is_dir()
            and path == path.resolve(strict=True), "Expected a managed quality test directory")
    budget = strict_json(guarded_read(path / "budget.json", MIB))
    require(budget.get("allowed") is True and type(budget["plannedBytes"]) is int, "Missing run budget")
    return path


def preview_root(path):
    path = path.absolute()
    if path.parent == RUNS:
        return local_root(path)
    require(path.parent == CURRENT and re.fullmatch("room-quality-preview-[0-9a-f]{16}", path.name)
            and path.is_dir() and path == path.resolve(strict=True), "Invalid private installation")
    return path


def copy_inputs(entries):
    """Only copy listed files. No source lock, profile, script logs or other caches are inherited."""
    # Resolve the directory tree once before the workers create sibling files.
    # Weakly resolving a missing path during concurrent mkdir is racy on Windows.
    for folder in sorted({entry[1].parent for entry in entries}):
        require(folder.resolve() == folder, f"Redirected parent: {folder}")
        folder.mkdir(parents=True, exist_ok=True)
        require(folder.resolve(strict=True) == folder, f"Redirected directory: {folder}")

    def copy_one(item):
        src, dst, digest = item
        require(src.is_file() and src.resolve(strict=True) == src, f"Redirected input: {src}")
        require(dst.parent.resolve(strict=True) == dst.parent and not dst.is_symlink(), f"Redirected output: {dst}")
        with src.open("rb") as reader, dst.open("xb") as writer:
            shutil.copyfileobj(reader, writer, 1024 * 1024)
        require(dst.stat().st_nlink == 1, "Shared copy")
        checked(dst, digest)

    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(copy_one, entries))


def resume_inputs(destination, entries):
    """Accept only exact immutable inputs before the save directory and launch manifest exist."""
    expected = {dst: digest for _, dst, digest in entries}
    require(expected and len(expected) == len(entries)
            and all(p.is_relative_to(destination) and ".." not in p.parts for p in expected),
            "Unexpected preview destinations")
    parents = {folder for path in expected for folder in path.parents if folder.is_relative_to(destination)}
    stack = [destination]
    present = {}
    while stack:
        folder = stack.pop()
        for path in folder.iterdir():
            info = path.lstat()
            require(not path.is_symlink() and not (getattr(info, "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 1024))
                    and path.resolve(strict=True) == path, "Redirected partial installation")
            if stat.S_ISDIR(info.st_mode):
                require(path in parents, f"Unexpected directory: {path}")
                stack.append(path)
            else:
                require(path in expected and stat.S_ISREG(info.st_mode) and info.st_nlink == 1,
                        f"Unexpected file: {path}")
                present[path] = expected[path]
    verify_files(present)
    return [entry for entry in entries if entry[1] not in present]


def validate_budget(snapshot, planned, *, run_limit=None):
    """Use the artifact budget's free-space decision and the run's declared byte limit."""
    require(type(snapshot) is dict and snapshot.get("allowed") is True and type(planned) is int and planned > 0,
            "Missing preview allocation")
    for key in ("usedBytes", "plannedBytes", "freeBytes", "reserveBytes"):
        value = snapshot.get(key)
        require(type(value) is int and value >= 0, "Invalid preview budget field " + key)
    require(snapshot["plannedBytes"] == planned and snapshot["freeBytes"] >= planned + snapshot["reserveBytes"],
            "Insufficient preview space")
    if run_limit is not None:
        require(type(run_limit) is int and snapshot["usedBytes"] + planned <= run_limit,
                "Preview run capacity exceeded")


def check_allocation(run, planned, *, inside_run):
    snapshot = strict_json(subprocess.check_output([
        sys.executable, "-B", ENGINE / "tools/artifact_budget.py", "--run", run,
        "--planned-bytes", str(planned)], cwd=ENGINE))
    if inside_run:
        limit = strict_json(guarded_read(run / "budget.json", MIB))["plannedBytes"]
        require(type(limit) is int and limit > 0, "Invalid run limit")
        validate_budget(snapshot, planned, run_limit=limit)
    else:
        validate_budget(snapshot, planned)


def deployment_inputs(host, files, marker):
    """A player may already include its installation marker in the file list."""
    deps = {Path(src): value for src, value in files.items()}
    require(len(deps) == len(files) and all(src.is_relative_to(host) and ".." not in src.parts for src in deps),
            "Duplicate or external installation dependency")
    require(deps.setdefault(host / MARKER, marker) == marker, "Conflicting installation marker")
    return deps


def install_preview(run, digest, *, cache_digest=None, resume=False):
    """Install a separate local version with an empty profile. Never replace any existing version."""
    run = local_root(run)
    require(re.fullmatch("[0-9a-f]{64}", digest), "Invalid preview digest")
    source = run / "private"
    checked(source / RECEIPT, digest)
    receipt = strict_json(guarded_read(source / RECEIPT, MIB))
    destination = CURRENT / ("room-quality-preview-" + digest[:16])
    require(CURRENT.resolve(strict=True) == CURRENT and destination.resolve() == destination
            and (destination.is_dir() if resume else not os.path.lexists(destination)),
            "Expected a new or explicitly resumed local version")
    with TemporaryDirectory(dir=run, prefix="preflight-") as temp:
        player_arguments(run, digest, Path(temp) / "settings.json")
    host = Path(receipt["handoff"]).parent
    handoff = strict_json(guarded_read(host / "handoff.json", 4 * MIB))
    deps = deployment_inputs(host, handoff["files"], receipt["marker"])
    local = destination / "host"
    dest = destination / "private"
    pending = [(src, local / src.relative_to(host), value) for src, value in deps.items()]
    inputs = strict_json(guarded_read(source / "inputs.json", 4 * MIB))
    pending.append((source / "inputs.json", dest / "inputs.json", receipt["materialized"]["inputs"]))
    pending.extend((source / "p" / rel, dest / "p" / rel, value) for rel, value in inputs.items())
    if cache_digest is not None:
        cache = Path("p/.azure/cache/vulkan")
        matches = [f for f in (source / cache).glob("*.azpc")
                   if re.fullmatch(r"vk1-[a-f0-9-]+\.azpc", f.name) and sha(f) == cache_digest]
        require(len(matches) == 1 and matches[0].stat().st_nlink == 1, "Missing verified local cache")
        pending.append((matches[0], dest / cache / matches[0].name, cache_digest))
    size = sum(src.stat().st_size for src, _, _ in pending)
    check_allocation(run, size + 32 * MIB, inside_run=False)
    if resume:
        missing = resume_inputs(destination, pending)
    else:
        destination.mkdir()
        missing = pending
    copy_inputs(missing)
    (dest / "save").mkdir()
    relocated = {k: str(local / Path(handoff[k]).relative_to(host)) for k in ("player", "runtime", "resources")}
    relocated["files"] = {str(local / src.relative_to(host)): value for src, value in deps.items()}
    save_json(local / "handoff.json", relocated)
    receipt.update(handoff=str(local / "handoff.json"), digest=sha(local / "handoff.json"),
                   sourceReceipt=digest, initialCache=cache_digest)
    save_json(dest / RECEIPT, receipt)
    result = sha(dest / RECEIPT)
    with TemporaryDirectory(dir=destination, prefix="check-") as temp:
        _, _, _, reason = player_arguments(destination, result, Path(temp) / "settings.json")
        require(reason == "factory-absent" and not list((dest / "save").iterdir()), "Unexpected user data")
    return {"folder": str(destination), "digest": result, "bytes": size, "files": len(pending)}


def deployment(handoff, digest, marker, *, installed=None):
    bound = handoff.is_relative_to(RUNS) if installed is None else handoff == installed / "host/handoff.json"
    require(handoff.is_absolute() and handoff.name == "handoff.json" and handoff == handoff.resolve(strict=True)
            and bound and re.fullmatch("[0-9a-f]{64}", digest), "Invalid player handoff")
    host = handoff.parent
    require((host / MARKER).resolve(strict=True) == host / MARKER, "Redirected installation marker")
    checked(host / MARKER, marker)
    exe, resources, runtime = matrix_host(handoff, digest)
    require(runtime == host / "runtime/bin" and exe == runtime / "AzurePlayer.exe"
            and resources == host / "resources", "Deployment root mismatch")
    return exe, resources, runtime


def lighting_options(enabled, handoff, *, per_sample=False):
    """Only enable the optional path when both lighting variants are pinned in the player inventory."""
    require(type(enabled) is bool and type(per_sample) is bool, "Invalid lighting option")
    if not enabled:
        return {}
    inventory = strict_json(guarded_read(handoff, 4 * MIB))
    base = handoff.parent / "resources/shaders"
    programs = {base / f"mesh{obj}{index}{clip}{field}_early_shared{lit}.frag.spv"
                for obj in ("", "_object") for index in ("", "_bindless")
                for clip in ("", "_clipmap") for field in ("", "_field") for lit in ("", "_lighting")}
    require(len(programs) == 32 and programs <= {Path(p) for p in inventory["files"]},
            "Player does not include the shared lighting shaders")
    return {"render.msaaSharedLighting": not per_sample}


def prepare(run, installation, handoff, digest, initial_tier, *, shared_lighting=False, picture_source=None,
            picture_progression=False, desktop_layout=False, main_source=None, script_tables=False, phase_voice=False,
            environment_shop=False, rest_voice=False, extra_story=False, small_talk=False):
    run = local_root(run)
    checked_initial_tier(initial_tier)
    require(type(desktop_layout) is bool, "Invalid desktop layout option")
    require(type(environment_shop) is bool and (not environment_shop or main_source is not None),
            "Environment shop requires the local story source")
    require(type(extra_story) is bool and (not extra_story or (environment_shop and script_tables)),
            "Extra episodes require script tables and the environment shop")
    require(type(rest_voice) is bool and (not rest_voice or phase_voice),
            "Rest dialogue requires the timed dialogue controller")
    require(type(small_talk) is bool and (not small_talk or rest_voice),
            "Small talk requires rest dialogue")
    require(type(phase_voice) is bool and type(script_tables) is bool
            and (not phase_voice or script_tables) and (not script_tables or main_source is not None),
            "Expected a complete data-backed preview for phase dialogue")
    root, files, lock = approved(installation)
    marker = files[(Path("session") / MARKER).as_posix()]
    exe, _, _ = deployment(handoff, digest, marker)
    lighting_options(shared_lighting, handoff)
    folder = run / "private"
    require(not folder.exists() and folder.resolve() == folder, "Expected fresh preview")
    reserve = (1120 if picture_source else 1088) + (4 if main_source is not None else 0)
    reserve += (4 if script_tables else 0) + (4 if phase_voice else 0)
    reserve += int(environment_shop) + (4 if rest_voice else 0) + (4 if extra_story else 0)
    reserve += 4 if small_talk else 0
    check_allocation(run, reserve * MIB, inside_run=True)
    folder.mkdir()
    token = "quality-" + uuid4().hex
    _, receipt = materialize(root, files, lock, folder / "p", token, interactive_tier=initial_tier,
                             picture_source=picture_source, picture_progression=picture_progression,
                             desktop_layout=desktop_layout, main_source=main_source, script_tables=script_tables,
                             phase_voice=phase_voice, environment_shop=environment_shop, rest_voice=rest_voice,
                             extra_story=extra_story, small_talk=small_talk)
    (folder / "save").mkdir()
    save_json(folder / RECEIPT, dict(schemaVersion=1, projectId=token, initialTier=initial_tier,
                                     source=PROJECT, handoff=str(handoff), digest=digest, marker=marker,
                                     player=sha(exe), materialized=receipt, sharedLighting=shared_lighting,
                                     pictureStory=picture_source is not None, pictureProgression=picture_progression,
                                     desktopLayout=desktop_layout))
    return sha(folder / RECEIPT)


def sample_ceiling(config, maximum):
    """Constrain the launch layer only. Lower tiers and committed selection stay intact."""
    require(type(maximum) is int and maximum in (1, 2, 4), "Expected a sample ceiling of 1, 2 or 4")
    values = config["values"]
    tier = checked_initial_tier(values[TIER])
    require(AA not in values and SAMPLES not in values, "Conflicting preview sample overrides")
    limited = dict(values)
    if tier != 0 and maximum == 1:
        limited[AA] = 1
    elif tier == 2 and maximum == 2:
        limited[SAMPLES] = 2
    return {**config, "values": limited}


def preview_configuration(project, profile, receipt, *, max_msaa=4):
    """Use the same default for the UI and startup selector. A valid save wins."""
    tier = checked_initial_tier(receipt["initialTier"])
    manifest = strict_json(guarded_read(project / ENTRY, 2 * MIB))
    require(re.fullmatch("quality-[0-9a-f]{32}", receipt["projectId"])
            and manifest["id"] == receipt["projectId"] and manifest["startupScene"] == "assets:/boot.azurelevel",
            "Wrong Room project or profile")
    script = guarded_read(project / SCRIPT, MIB).decode("utf8")
    require(script.count(f"quality, percent, optionsLocale = {tier}, 100, nil") == 1, "Inconsistent UI default")
    require(not (project / "config/engine-settings.json").exists(), "Unexpected authored preview settings")
    config, source = tier_restart_layer(project, profile, initial_tier=tier)
    return sample_ceiling(config, max_msaa), source


def check_private_inputs(project, inventory, files):
    require(inventory["linkedBytes"] == inventory["mediaCount"] == 0
            and len(files) == inventory["files"] and all(
                (k == ENTRY or k.startswith("assets/")) and ".." not in Path(k).parts
                and (project / k).is_relative_to(project) for k in files), "Invalid project inventory")
    paths = {project / k: v for k, v in files.items()}
    require(len(paths) == len(files) and all(path.stat().st_nlink == 1 for path in paths), "Shared preview input")
    verify_files(paths)


def player_arguments(run, digest, settings, *, max_msaa=4, per_sample=False):
    run = preview_root(run)
    folder = run / "private"
    project, profile = folder / "p", folder / "save"
    require(folder.resolve(strict=True) == folder and project.resolve(strict=True) == project
            and profile.resolve(strict=True) == profile and profile.is_dir(), "Redirected preview")
    require(settings.is_absolute() and settings.is_relative_to(run) and settings.resolve() == settings
            and not settings.is_relative_to(folder), "Expected private temporary settings outside the project")
    checked(folder / RECEIPT, digest)
    receipt = strict_json(guarded_read(folder / RECEIPT, MIB))
    inventory = receipt["materialized"]
    require(receipt["schemaVersion"] == 1 and receipt["source"] == PROJECT,
            "Unexpected project assembly")
    installed = None if run.parent == RUNS else run
    if installed:
        require(receipt["sourceReceipt"][:16] == installed.name[-16:], "Mismatched local version")
    exe, resources, _ = deployment(Path(receipt["handoff"]), receipt["digest"], receipt["marker"], installed=installed)
    checked(exe, receipt["player"])
    checked(folder / "inputs.json", inventory["inputs"])
    files = strict_json(guarded_read(folder / "inputs.json", 4 * MIB))
    base = {ENTRY, LEVEL, UI, SCRIPT, STARTUP, TRANSITION}
    from .room_main_story import check_content
    check_content(base, inventory, files, receipt.get("pictureStory", False), receipt.get("pictureProgression", False))
    check_private_inputs(project, inventory, files)
    if "desktopLayout" in receipt:
        from .room_graphics_panel import verify_layout
        panel = (strict_json(guarded_read(project / ENTRY, MIB)), guarded_read(project / UI, MIB).decode("utf8"),
                 guarded_read(project / SCRIPT, MIB).decode("utf8"))
        verify_layout(receipt["desktopLayout"], *panel)
        if receipt["desktopLayout"]:
            from .room_graphics_defaults import verify_defaults
            verify_defaults(*panel)
    config, source = preview_configuration(project, profile, receipt, max_msaa=max_msaa)
    config["values"].update(lighting_options(receipt.get("sharedLighting", False), Path(receipt["handoff"]),
                                               per_sample=per_sample))
    save_json(settings, config)
    args = [exe, "--project", project / ENTRY, "--resource-root", resources, "--save-root", profile,
            "--width", 1280, "--height", 720, "--project-settings", settings]
    return list(map(str, args)), resources, config, source


def environment(resources):
    env = {k: v for k, v in os.environ.items() if not k.startswith("AZURERENDER_")}
    env.update(AZURERENDER_RESOURCE_ROOT=str(resources), AZURERENDER_REUSE_LEVEL_COMPONENTS="1",
               AZURERENDER_PARALLEL_MATERIAL_PIPELINES="1")
    return env


def main():
    parser = ArgumentParser(description=__doc__)
    tasks = parser.add_subparsers(required=True, dest="task")
    stage = tasks.add_parser("prepare")
    stage.add_argument("--installation", required=True, type=Path)
    stage.add_argument("--handoff", required=True, type=Path)
    stage.add_argument("--initial-tier", type=int, choices=(0, 1, 2), default=1)
    stage.add_argument("--shared-lighting", action="store_true", help="Share lighting for eligible MSAA surfaces")
    stage.add_argument("--desktop-panel", action="store_true", help="Enable the desktop graphics drop-down layout")
    stage.add_argument("--main-story-source", type=Path, help="Complete the main route from a local export")
    stage.add_argument("--script-tables", action="store_true", help="Bind the main route with Lua library set version 2")
    stage.add_argument("--phase-voice", action="store_true", help="Enable work and break dialogue with --script-tables")
    stage.add_argument("--environment-shop", action="store_true", help="Enable the point grant and window purchases")
    stage.add_argument("--rest-voice", action="store_true", help="Add monologues and facial motion to --phase-voice")
    stage.add_argument("--extra-story", action="store_true", help="Enable the three purchased environment episodes")
    stage.add_argument("--small-talk", action="store_true", help="Add start and break conversations to --rest-voice")
    stage.add_argument("--picture-source", type=Path, help="Mount the picture book chapter from a local export")
    stage.add_argument("--picture-progression", action="store_true", help="Enable both episodes and the mug collection")
    install = tasks.add_parser("install")
    install.add_argument("--cache-digest")
    install.add_argument("--resume-incomplete", action="store_true")
    launch = [tasks.add_parser("check"), tasks.add_parser("play")]
    for task in launch:
        task.add_argument("--max-msaa", type=int, choices=(1, 2, 4), default=4,
                          help="Limit geometry samples for this launch. 1 selects single-sample edge filtering")
        task.add_argument("--per-sample-lighting", action="store_true",
                          help="Use sample-rate shading on a shared lighting installation for this launch")
    for task in (stage, install, *launch):
        task.add_argument("--run", required=True, type=Path)
        task.add_argument("--digest", required=True)
    args = parser.parse_args()
    run = preview_root(args.run)
    if args.task == "install":
        print(json.dumps(install_preview(run, args.digest, cache_digest=args.cache_digest,
                                         resume=args.resume_incomplete)))
        return 0
    if args.task == "prepare":
        print(prepare(run, args.installation, args.handoff.absolute(), args.digest, args.initial_tier,
                      shared_lighting=args.shared_lighting,
                      main_source=args.main_story_source.absolute() if args.main_story_source else None,
                      script_tables=args.script_tables, phase_voice=args.phase_voice,
                      environment_shop=args.environment_shop, rest_voice=args.rest_voice, extra_story=args.extra_story,
                      small_talk=args.small_talk,
                      picture_source=args.picture_source.absolute() if args.picture_source else None,
                      picture_progression=args.picture_progression, desktop_layout=args.desktop_panel))
        return 0
    with TemporaryDirectory(dir=run, prefix="launch-") as temp:
        cmd, resources, config, source = player_arguments(
            run, args.digest, Path(temp) / "settings.json", max_msaa=args.max_msaa,
            per_sample=args.per_sample_lighting)
        print(json.dumps(dict(settings=config, source=source)), flush=True)
        if args.task == "play":
            return subprocess.run(cmd, cwd=run / "private", env=environment(resources)).returncode
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

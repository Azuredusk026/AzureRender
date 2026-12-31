"""Publish through the Vulkan editor, move the game and run with an isolated PATH."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import tempfile
import time
import build_game
from game_package_fixture import record_publication, require_publication, reuse_fixture_id


def run(command, cwd, env=None, success=True, timeout=180):
    result = subprocess.run(list(map(str, command)), cwd=cwd, env=env, capture_output=True,
        text=True, encoding="utf-8", errors="replace", timeout=timeout)
    assert (result.returncode == 0) == success, result.stdout + result.stderr
    return result.stdout + result.stderr


def move_after_process_exit(source, destination):
    # Windows may briefly retain an executable image or a scanner handle after
    # the editor and its build child have exited. The move must still succeed.
    deadline = time.monotonic() + 10
    while True:
        try:
            source.rename(destination)
            return
        except PermissionError as error:
            if getattr(error, "winerror", None) not in (5, 32) or time.monotonic() >= deadline:
                raise
            time.sleep(0.1)


def verify_publication(output, evidence):
    log = (evidence / "editor.log").read_text(encoding="utf-8")
    report = evidence / "editor-report.json"
    editor_report = json.loads(report.read_text(encoding="utf-8"))
    assert [action["command"] for action in editor_report["editorActions"]] == ["build", "wait-build"], editor_report
    assert all(item["passed"] for item in editor_report["editorActions"]), editor_report
    assert "VUID-" not in log and "Validation Error" not in log and "Allocator after unload: buffers=0 images=0" in log, log
    manifest = build_game.verify_package(output)
    assert all("AzureRender.exe" not in item["path"] and "AzureMetaGen.exe" not in item["path"] for item in manifest["files"])
    assert not (output / "bin/rmlui_debugger.dll").exists()
    assert (output / "bin/msvcp140.dll").is_file() and (output / "bin/vcruntime140.dll").is_file()
    forbidden = build_game.PRIVATE_NAMES | build_game.GENERATED_NAMES
    for item in manifest["files"]:
        assert not forbidden.intersection(pathlib.PurePosixPath(item["path"]).parts), item["path"]
    return manifest


def publish(args, root, output, evidence):
    engine, project = root / "Release engine", root / "New game"
    if args.installed_engine:
        shutil.copytree(args.installed_engine.resolve(), engine)
    else:
        run(["cmake", "--install", args.build_dir.resolve(), "--config", "Release", "--prefix", engine], root)
    player = engine / "bin/AzurePlayer.exe"
    run([player, "--create-game", project], root)
    reuse_fixture_id(project / "project.azureproject", output, evidence / "player.log")
    script = project / "assets/player.lua"
    startup = script.read_text(encoding="utf-8").replace("local autoplay = false", "local autoplay = true")
    script.write_text(startup, encoding="utf-8")
    # The same output can be reused by later regression runs.
    actions = [{"frame": 1, "command": "build", "install": str(engine), "output": str(output), "replace": output.exists()},
               {"frame": 2, "command": "wait-build"}]
    task, report = root / "actions.json", evidence / "editor-report.json"
    task.write_text(json.dumps(actions), encoding="utf-8")
    log = run([args.editor.resolve(), "--editor-close-policy", "save", "--editor-project", project / "project.azureproject", "--editor-actions", task,
               "--smoke-frames", "8", "--fixed-frame-step", "--runtime-report", report], root,
              env=dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(root.resolve() / "editor-config")))
    (evidence / "editor.log").write_text(log, encoding="utf-8")
    manifest = verify_publication(output, evidence)
    original_manifest = (output / "game_manifest.json").read_bytes()
    # A real broken dependency must fail before replacing the valid package.
    sound = project / "assets/portal.wav"
    sound.rename(sound.with_suffix(".wav.hidden"))
    failure = run(["python", engine / "share/AzureRender/tools/build_game.py", "--project", project / "project.azureproject",
                   "--install", engine, "--output", output, "--replace"], root, success=False)
    assert "dependency" in failure.lower(), failure
    assert (output / "game_manifest.json").read_bytes() == original_manifest
    sound.with_suffix(".wav.hidden").rename(sound)
    (evidence / "failure-rollback.log").write_text(failure, encoding="utf-8")
    move_after_process_exit(project, root / "Source unavailable")
    move_after_process_exit(engine, root / "Engine unavailable")
    return manifest


def play_isolated(root, output, evidence, manifest):
    env = {key.upper(): value for key, value in os.environ.items() if not key.upper().startswith("AZURERENDER_")}
    env["PATH"] = str(pathlib.Path(env["SYSTEMROOT"]) / "System32")
    moved = root / "Moved game with spaces"
    assert moved.resolve().parent == root.resolve() and not moved.exists()
    shutil.move(output, moved)
    try:
        report = evidence / "player-report.json"
        log = run([env["COMSPEC"], "/d", "/c", "start-game.cmd", "--smoke-frames", "180", "--fixed-frame-step",
                   "--runtime-report", report], moved, env)
        log += (moved / "captures/game-startup.log").read_text(encoding="utf-8")
        (evidence / "player.log").write_text(log, encoding="utf-8")
        data = json.loads(report.read_text(encoding="utf-8"))
        hero = next(node for node in data["nodes"] if node["id"] == "hero")
        assert data["scene"] == "destination" and data["levelRevision"] == 2 and data["fixedSteps"] == 179, data
        assert hero["translation"][0] > 5 and 0.8 < hero["translation"][1] < 1.2, data
        assert data["audioStarts"] > 0 and data["uiDrawCalls"] > 0 and data["animationFrames"] > 0, data
        assert not data["scriptErrors"] and not data["presentationErrors"], data
        assert "VUID-" not in log and "Validation Error" not in log and "Allocator after unload: buffers=0 images=0" in log, log
        build_game.verify_package(moved)
        immutable = moved / "game/assets/player.lua"
        saved = immutable.read_bytes()
        try:
            immutable.write_bytes(saved + b"\n-- tamper\n")
            try:
                build_game.verify_package(moved)
            except ValueError as error:
                assert "game/assets/player.lua" in str(error), error
            else:
                raise AssertionError("Tamper was accepted")
        finally:
            immutable.write_bytes(saved)
        for runtime_data in (moved / "captures", moved / "game/.azure"):
            if runtime_data.exists():
                assert runtime_data.resolve() == runtime_data and runtime_data.is_relative_to(root)
                shutil.rmtree(runtime_data)
    finally:
        assert not output.exists() and moved.resolve().parent == root.resolve()
        shutil.move(moved, output)
    build_game.verify_package(output)
    summary = {"status": "passed", "package": str(output), "files": len(manifest["files"]),
        "isolatedPath": env["PATH"], "movedDirectory": True, "sourceUnavailable": True, "engineUnavailable": True,
        "dependencyFailureRollback": True, "tamperRejected": True, "scene": data["scene"],
        "fixedSteps": data["fixedSteps"], "hero": hero["translation"], "audioStarts": data["audioStarts"],
        "uiDrawCalls": data["uiDrawCalls"], "animationFrames": data["animationFrames"]}
    (evidence / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--build-dir", type=pathlib.Path)
    source.add_argument("--installed-engine", type=pathlib.Path,
                        help="Verify a completed installation in a disposable copy")
    parser.add_argument("--editor", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--evidence", required=True, type=pathlib.Path)
    parser.add_argument("--publish-only", action="store_true", help="Record a publication for a later CTest run")
    args = parser.parse_args()
    checkpoint = os.environ.get("AZURE_GAME_PUBLISH_SHA256")
    if args.publish_only and (checkpoint is not None or "CTEST_INTERACTIVE_DEBUG_MODE" in os.environ):
        parser.error("Only a direct publication command may stop before replay")
    if args.installed_engine and (args.publish_only or checkpoint is not None):
        parser.error("Staged publication requires --build-dir")
    output, evidence = args.output.resolve(), args.evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="azure_game_publish_") as temporary:
        root = pathlib.Path(temporary)
        if checkpoint is None:
            manifest = publish(args, root, output, evidence)
        else:
            require_publication(args.build_dir, args.editor, output, evidence, checkpoint)
            manifest = verify_publication(output, evidence)
            assert "dependency" in (evidence / "failure-rollback.log").read_text(encoding="utf-8").lower()
        assert not (root / "New game").exists() and not (root / "Release engine").exists()
        if not args.publish_only:
            play_isolated(root, output, evidence, manifest)

    if args.publish_only:
        digest = record_publication(args.build_dir, args.editor, output, evidence)
        print(json.dumps({"publicationSha256": digest}), flush=True)


if __name__ == "__main__":
    main()

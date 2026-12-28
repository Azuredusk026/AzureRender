"""Exercise the shipping publication panel and its immutable delivery receipt."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import time
import uuid

from editor_test_host import EditorHost


def fill(host, target, value):
    host.click(target)
    for down in (True, False):
        host.call('input', event=dict(action='key', key='A', ctrl=down, down=down))
        host.frames()
    host.call('input', event=dict(action='text', text=str(value)))
    host.frames()


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def observe_commands(host):
    """Record the shipped descriptors alongside the UI evidence, including idle restrictions."""
    commands = host.call("describe")["edits"]
    ids = {item["id"] for item in commands}
    assert len(commands) == len(ids)
    assert {"project.build", "project.build.cancel", "project.build.verify",
            "project.build.play", "project.build.stop", "document.save",
            "node.create", "content.undo", "path.choose", "history.undo"} <= ids


def open_panel(host):
    observe_commands(host)
    host.click("build")
    workspace = host.workspace()
    if "project.build" not in workspace["widgets"] and "tab.build" in workspace["widgets"]:
        host.click("tab.build")
        workspace = host.workspace()
    assert {"project.build", "output.path", "install.path"} <= workspace["widgets"].keys()
    return workspace


def screenshot(host, label):
    """Capture the editor's actual swapchain, including the dock and status bar."""
    if not label.startswith("template-"):
        # Move off the button so a delayed tooltip cannot cover the receipt.
        host.call("input", event=dict(action="mouse", target="build", down=False, offset=[140, 0]))
        host.frames()
    resource_root = os.environ.get("AZURERENDER_RESOURCE_ROOT")
    if not resource_root:
        return host.screenshot(label)
    host.call("screenshot", label=label)
    host.frames()
    source = Path(resource_root) / "captures" / f"{label}.png"
    assert source.is_file(), source
    destination = host.output / source.name
    shutil.copyfile(source, destination)
    return destination


def click_visible(host, target):
    workspace = host.workspace()
    x, y, width, height = workspace["widgets"][target]
    left, top, w, h = workspace["panels"]["build"]["rect"]
    assert (max(left, 0) <= x < x + width <= min(left + w, 1920) + 1 and
            max(top, 0) <= y < y + height <= min(top + h, 1080) + 1), (target, x, y, width, height, left, top, w, h)
    host.click(target)


def check_preview(host, source, captured):
    from PIL import Image, ImageChops, ImageStat
    x, y, w, h = host.workspace()["widgets"]["project.build.thumbnail"]
    left, top, right, bottom = map(round, (x, y, x + w, y + h))
    with Image.open(captured) as screen, Image.open(source) as reference:
        assert 0 <= left < right <= screen.width and 0 <= top < bottom <= screen.height
        actual = screen.crop((left, top, right, bottom)).convert("RGB")
        expected = reference.convert("RGB").resize(actual.size, Image.Resampling.BOX)
        delta = ImageStat.Stat(ImageChops.difference(actual, expected)).mean
        assert max(delta) < 15, (delta, actual.size)
        return {"rect": [left, top, right, bottom], "meanAbsoluteError": delta}


def wait_job(host, action, published, label, *, expect_success=True, timeout=240):
    deadline = time.monotonic() + timeout
    observed = []
    captured = stopped = False
    startup = published / "captures/game-startup.log"
    while time.monotonic() < deadline:
        host.frames()
        receipt = host.workspace()["build"]
        assert receipt["action"] == action, receipt
        if not receipt["running"]:
            assert receipt["message"] and receipt["passed"] == expect_success, receipt
            assert Path(receipt["resultOutput"]) == published, receipt
            break
        stage = receipt["progress"]
        if not observed or observed[-1] != stage:
            observed.append(stage)
            print(label, stage, flush=True)
        if action == "publish" and not captured and stage in {"runtime", "startup", "archive"}:
            screenshot(host, label + "-progress")
            captured = True
        if action == "play" and stage == "playing" and not stopped:
            # A previous self-test must not be counted as a successful live launch.
            if startup.exists() and "Completed developer views" in startup.read_text("utf-8", errors="replace"):
                host.frames(18)
                screenshot(host, label + "-live")
                click_visible(host, "project.build.stop")
                stopped = True
        time.sleep(0.3)
    else:
        raise AssertionError(f"Timed out during {action}: {observed}")
    assert not receipt["cancelled"]
    if expect_success:
        assert not any(n["source"].startswith("project.build") for n in host.workspace()["feedback"])
    if action == "play" and expect_success:
        text = startup.read_text("utf-8", errors="replace")
        frames = re.search(r"Rendered frames: (\d+)", text)
        assert stopped and frames and int(frames[1]) > 0, text[-1800:]
        assert "Allocator after unload: buffers=0 images=0" in text and "VUID-" not in text
        receipt["playedFrames"] = int(frames[1])
        shutil.copyfile(startup, host.output / (label + "-player.log"))
    log = Path(receipt["resultLog"])
    shutil.copyfile(log, host.output / (label + ".log"))
    receipt["observedStages"] = observed
    if action == "publish" and receipt["previewFrames"]:
        while "project.build.thumbnail" not in host.workspace()["widgets"]:
            assert time.monotonic() < deadline, "Missing self-test preview"
            host.frames()
        capture = screenshot(host, label + "-result")
        receipt["thumbnail"] = check_preview(host, published / "captures/publish-preview.png", capture)
    else:
        screenshot(host, label + "-result")
    receipt["panelRect"] = host.workspace()["panels"]["build"]["rect"]
    return receipt


def seed_pipeline_cache(project, cache):
    """Optionally reuse a device cache for a disposable project's editor. Never ship it."""
    if cache is None:
        return
    if cache.suffix != ".azpc" or not cache.is_file():
        raise ValueError(f"Expected a Vulkan pipeline cache file: {cache}")
    target = project / ".azure/cache/vulkan" / cache.name
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(cache, target)
    assert digest(target) == digest(cache)


def run(executable, install, output, *, source, archive, test_launch, verify, play, tamper, pipeline_cache=None):
    root = output / ("run-" + uuid.uuid4().hex[:8])
    project = root / "source"
    assert not root.is_relative_to(source)
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "__pycache__"))
    seed_pipeline_cache(project, pipeline_cache)
    descriptor = project / "project.azureproject"
    config = json.loads(descriptor.read_bytes())
    published = root / "首次发布"
    published.mkdir()
    next_target = root / "下次发布"
    checks = {}
    with EditorHost(executable, descriptor, root / "editor") as host:
        panel = open_panel(host)
        if executable.parent.parent == install:
            assert Path(panel["build"]["install"]) == install, panel["build"]
        else:
            fill(host, "install.path", install)
        fill(host, "output.path", published)
        if archive:
            click_visible(host, "project.build.archive")
        if test_launch:
            click_visible(host, "project.build.test-launch")
        setup = host.workspace()["build"]
        assert setup["archive"] == archive and setup["testLaunch"] == test_launch and not setup["replace"], setup
        screenshot(host, "publish-setup")
        click_visible(host, "project.build")
        receipt = checks["publish"] = wait_job(host, "publish", published, "publish")
        assert receipt["projectId"] == config["id"] and (published / receipt["entry"]).is_file()
        manifest = published / "game_manifest.json"
        files = json.loads(manifest.read_bytes())["files"]
        assert receipt["manifestSha256"] == digest(manifest)
        assert receipt["files"] == len(files) and receipt["bytes"] == sum(row["size"] for row in files)
        assert not any(row["path"].startswith(("share/AzureRender/examples/", "share/AzureRender/tools/"))
                       for row in files), "An authoring template or build tool leaked into the game"
        assert Path(receipt["resultLog"]) == project / ".azure/game-build.log"
        if archive:
            bundle = published.with_suffix(".zip")
            assert receipt["archiveSha256"] == digest(bundle)
            assert receipt["archiveBytes"] == bundle.stat().st_size
        if test_launch:
            preview = published / "captures/publish-preview.png"
            assert receipt["previewFrames"] == 4 and digest(preview) == receipt["previewSha256"]
            shutil.copyfile(preview, host.output / "independent-game.png")
        fill(host, "output.path", next_target)
        workspace = host.workspace()
        assert Path(workspace["build"]["output"]) == next_target
        assert Path(workspace["build"]["resultOutput"]) == published
        assert "project.build.reveal" in workspace["widgets"]
        assert ("project.build.preview" in workspace["widgets"]) == test_launch
        assert ("project.build.zip" in workspace["widgets"]) == archive
        if tamper:
            # Touch only the new disposable output. An altered package must never reach a live Player.
            file = published / "start-game.cmd"
            original = file.read_bytes()
            try:
                file.write_bytes(bytes(len(original)))
                click_visible(host, "project.build.play")
                rejected = checks["reject"] = wait_job(host, "play", published, "tamper", expect_success=False)
                assert "hash mismatch" in rejected["message"] and "playing" not in rejected["observedStages"]
                assert "project.build.play" not in host.workspace()["widgets"]
            finally:
                file.write_bytes(original)
        if verify or tamper:
            click_visible(host, "project.build.verify")
            checks["verify"] = wait_job(host, "verify", published, "verify")
        if play:
            startup = published / "captures/game-startup.log"
            if startup.exists():
                startup.rename(host.output / "startup-test.log")
            click_visible(host, "project.build.play")
            checks["play"] = wait_job(host, "play", published, "play")
        for row in checks.values():
            assert row["manifestSha256"] == receipt["manifestSha256"] and row["archiveSha256"] == receipt["archiveSha256"]
            assert row["previewSha256"] == receipt["previewSha256"]
        assert not next_target.exists()
        assert not list((project / ".azure").glob("cancel-build-*"))
    result = dict(passed=True, originalOutput=str(published), formAfterPublish=str(next_target),
                  log=receipt["resultLog"], checks=checks, physicalInput=False, setup=setup,
                  editor=digest(executable), images={p.name: digest(p) for p in host.output.glob("*.png")})
    (root / "summary.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"passed": True, "checks": list(checks), "summary": str(root / "summary.json")}, ensure_ascii=False))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path, help="Reuse a local .azpc in the disposable editor only")
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1] / "assets_public/scene_inspector",
                        help="Fixture directory with a self-contained project.azureproject")
    parser.add_argument("--archive", action="store_true")
    parser.add_argument("--test-launch", action="store_true")
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--play", action="store_true")
    parser.add_argument("--tamper", action="store_true", help="Check refusal and recovery on a disposable copy")
    args = parser.parse_args()
    run(args.executable.resolve(), args.install.resolve(), args.output.resolve(), source=args.project.resolve(),
        archive=args.archive, test_launch=args.test_launch, verify=args.verify, play=args.play, tamper=args.tamper,
        pipeline_cache=args.pipeline_cache)

"""Exercise publish preflight failures and recovery through the production panel."""
import engine_paths
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import time

from create_playable_project import create
from editor_test_host import EditorHost
from test_editor_publish_receipt import click_visible, fill, open_panel, screenshot, seed_pipeline_cache

OLD_LOG = "Previous build log from the fixture"
ATTEMPTS = (
    ("缺少 Python", "Installed Python builder runtime missing"),
    ("缺少脚本", "Game build tool missing"),
)


def prepare(project, workflow):
    if workflow == "exploration":
        create(project)
    else:
        source = engine_paths.ROOT / "assets_public/scene_inspector"
        shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure"))
    return project / "project.azureproject"


def wait_receipt(host, output):
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        receipt = host.workspace()["build"]
        if not receipt["running"] and receipt["message"] and Path(receipt["resultOutput"]) == output:
            return receipt
        host.frames()
    raise AssertionError(f"No receipt for {output}")


def cancel_publish(host, install, output):
    fill(host, "install.path", install)
    fill(host, "output.path", output)
    click_visible(host, "project.build.archive")
    click_visible(host, "project.build")
    deadline = time.monotonic() + 45
    observed = []
    while time.monotonic() < deadline:
        host.frames()
        current = host.workspace()["build"]
        assert current["running"], current
        stage = current["progress"]
        if not observed or observed[-1] != stage:
            observed.append(stage)
        if current["canCancel"] and stage in {"validate-project", "runtime", "validate-package", "index", "archive"}:
            click_visible(host, "project.build.cancel")
            break
    else:
        raise AssertionError(f"Missing cancellable stage: {observed}")
    receipt = wait_receipt(host, output)
    assert receipt["cancelled"] and not receipt["passed"] and not receipt["manifestSha256"], receipt
    assert "Publishing cancelled" in Path(receipt["resultLog"]).read_text(encoding="utf-8")
    assert output.is_dir() and not any(output.iterdir()) and not output.with_suffix(".zip").exists()
    assert not list(output.parent.glob("." + output.name + "-candidate-*"))
    assert not list(Path(receipt["resultLog"]).parent.glob("cancel-build-*"))
    assert not any(n["source"].startswith("project.build") for n in host.workspace()["feedback"])
    screenshot(host, "publish-cancelled")
    return {"stages": observed, "receipt": receipt}


def check(executable, directory, workflow, observe_only, install_for_cancel=None, pipeline_cache=None):
    project = prepare(directory / "project", workflow)
    seed_pipeline_cache(project.parent, pipeline_cache)
    installs = [directory / label for label, _ in ATTEMPTS]
    installs[0].mkdir(parents=True)
    fake_python = installs[1] / "share/AzureRender/tools/python/python.exe"
    # The second invalid installation reaches the tool check before any process starts.
    fake_python.parent.mkdir(parents=True)
    fake_python.touch()
    log_path = project.parent / ".azure/game-build.log"
    observations = []
    # Cold 3D material pipelines can take over 50 s before the editor publishes its endpoint.
    with EditorHost(executable, project, directory / "editor", startup_timeout=75) as host:
        host.click("save")
        baseline = host.query("document.contentHash")
        history = host.workspace()["undoCount"]
        log_path.parent.mkdir(exist_ok=True)
        log_path.write_text(OLD_LOG + "\n", encoding="utf-8")
        open_panel(host)
        for index, (install, (_, reason)) in enumerate(zip(installs, ATTEMPTS), 1):
            output = directory / f"待发布 {index}"
            fill(host, "install.path", install)
            fill(host, "output.path", output)
            host.click("project.build")
            receipt = wait_receipt(host, output)
            assert not receipt["passed"] and reason in receipt["message"], receipt
            assert output.is_dir() and not any(output.iterdir()) and Path(receipt["resultLog"]) == log_path
            if not observe_only:
                active = [n["message"] for n in host.workspace()["feedback"] if n["source"] == "project.build"]
                assert active == [receipt["message"]], active
            log = log_path.read_text(encoding="utf-8") if log_path.exists() else ""
            current = reason in log and OLD_LOG not in log
            # The previous attempted installation must not identify the current receipt.
            if index > 1:
                current = current and ATTEMPTS[index - 2][1] not in log
            observations.append({"attempt": index, "logMatchesReceipt": current,
                                 "message": receipt["message"], "log": log})
            assert host.query("document.contentHash") == baseline
            assert host.workspace()["undoCount"] == history and not host.workspace()["dirty"]
            if index == 2:
                label = f"publish-failure-{'baseline' if observe_only else 'verified'}-{workflow}"
                screenshot(host, label)
        cancelled = None
        if install_for_cancel:
            cancelled = cancel_publish(host, install_for_cancel, directory / "取消发布")
            assert host.query("document.contentHash") == baseline
            assert host.workspace()["undoCount"] == history and not host.workspace()["dirty"]
        # The view can resume editing immediately after the failed or cancelled attempts.
        host.click("outliner.create")
        host.click("preset.empty")
        assert host.workspace()["undoCount"] == history + 1
        host.click("menu.Edit")
        host.click("menu.Undo")
        assert host.query("document.contentHash") == baseline
    if not observe_only:
        assert all(item["logMatchesReceipt"] for item in observations), "Each failure must replace the previous publish log"
    return {"workflow": workflow, "attempts": observations, "cancel": cancelled, "editingRecovered": True,
            "physicalInput": False}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path, help="Reuse a local .azpc in the disposable editor only")
    parser.add_argument("--workflow", choices=("exploration", "inspector", "all"), default="all",
                        help="Run one workflow when each editor launch needs its own validation window")
    parser.add_argument("--observe-only", action="store_true")
    parser.add_argument("--install", type=Path, help="Also test cancellation with a real Release installation")
    args = parser.parse_args()
    executable = args.executable.resolve()
    root = args.output.resolve()
    root.mkdir(parents=True)
    install = args.install.resolve() if args.install else None
    workflows = ("exploration", "inspector") if args.workflow == "all" else (args.workflow,)
    cases = [check(executable, root / name, name, args.observe_only, install if name == "inspector" else None,
                   args.pipeline_cache)
             for name in workflows]
    result = {"mode": "baseline-observation" if args.observe_only else "acceptance",
              "executableSha256": hashlib.sha256(executable.read_bytes()).hexdigest(), "cases": cases}
    (root / "summary.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, ensure_ascii=False))

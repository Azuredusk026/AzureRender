"""Diagnose a missing reply clip, rebind it in the editor and replay all captions."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil
import subprocess

from editor_test_host import EditorHost
from test_editor_reply_locales import EDITED, LINES, captions, playback, write_tone
from project_data import digest, read, save


def voice(project):
    level = read(project.parent / "assets/menu.azurelevel")
    speaker = next(n for n in level["nodes"] if n["id"] == "observer")
    return speaker["components"]["azure.audio-source"]["data"]


def run(editor, player, source, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    root = output / "小剧场"
    shutil.copytree(source.parent, root, ignore=shutil.ignore_patterns(".azure", "reply.wav"))
    project = root / source.name
    original = source.parent / "assets/reply.wav"
    assert original.is_file() and not (root / "assets/reply.wav").exists()
    expected = dict(LINES, Pt=EDITED)
    assert captions(project) == expected
    before = voice(project)
    missing = output / "missing"
    missing.mkdir()
    command = [player, "--project", project, "--resource-root", missing, "--smoke-frames", "4"]
    attempt = subprocess.run(command, cwd=missing, capture_output=True, timeout=45)
    diagnostic = (attempt.stdout + attempt.stderr).decode("utf-8")
    (missing / "player.log").write_text(diagnostic, encoding="utf-8")
    assert attempt.returncode != 0 and "Missing virtual asset dependency: assets:/reply.wav" in diagnostic, diagnostic
    # A damaged file passes dependency discovery and reaches the decoder during playback.
    damaged = root / "assets/reply.wav"
    damaged.write_bytes(original.read_bytes()[:16])
    damaged_hash = digest(damaged)
    unavailable = playback(player, project, output / "damaged", {"Pt": EDITED, "Ja": LINES["Ja"]}, missing=True)
    for result in unavailable.values():
        assert any("Truncated WAV container" in message for message in result["diagnostics"]), result
    replacement = root / "assets/retake.wav"
    write_tone(replacement, 660)
    assert digest(replacement) != digest(original)
    with EditorHost(editor, project, output / "repair") as host:
        host.edit("node.select", id="observer")
        identity = host.edit("asset.inspect", asset="assets:/retake.wav")["id"]
        host.edit("component.field", type="azure.audio-source", field="asset", value=identity)
        assert host.workspace()["dirty"]
        host.click("save")
        assert not host.workspace()["dirty"]
    assert voice(project) == dict(before, asset=identity) and captions(project) == expected
    with EditorHost(editor, project, output / "reopen") as host:
        host.edit("node.select", id="observer")
        assert host.edit("asset.inspect", asset=identity)["path"] == "assets:/retake.wav"
        assert not host.workspace()["dirty"]
    restored = playback(player, project, output / "restored", expected, sound=replacement.name)
    assert digest(damaged) == damaged_hash
    save(output / "summary.json", dict(before=before, after=voice(project), missingExit=attempt.returncode,
         missingDiagnostic=diagnostic.strip(), damaged=unavailable, damagedSha256=damaged_hash, restored=restored,
         originalSha256=digest(original), retakeSha256=digest(replacement),
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("editor", "player", "project", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    run(args.editor.resolve(), args.player.resolve(), args.project.resolve(), args.output.resolve())

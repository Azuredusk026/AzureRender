"""Bind a movable game to its last replay and the publication being checked."""
import json
from pathlib import Path

import engine_paths
from cli.release import build_game, game_delivery, game_public_assets


def reuse_fixture_id(project, output, player_log):
    """Continue only this fixture's previous release, never a foreign output."""
    index = output / "game_manifest.json"
    if not index.is_file() or not player_log.is_file():
        return
    previous = json.loads(index.read_bytes())
    current = json.loads(project.read_bytes())
    identifier = previous.get("projectId")
    if (not isinstance(identifier, str) or not identifier or previous.get("name") != current["name"]
            or f"Project loaded: {current['name']} ({identifier})" not in player_log.read_text(
                encoding="utf-8", errors="replace").splitlines()):
        return
    current["id"] = identifier
    project.write_text(json.dumps(current, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def publication_inputs(build, editor, output, evidence):
    """Identify the programs, publication, build scripts and logs of one successful publish."""
    tools = [Path(__file__), Path(__file__).with_name("test_game_package.py")]
    tools.extend(Path(module.__file__) for module in (engine_paths, build_game, game_delivery, game_public_assets))
    logs = ("editor-report.json", "editor.log", "failure-rollback.log")
    return {
        "paths": [str(p.resolve()) for p in (build, editor, output, evidence)],
        "editor": build_game.digest(editor),
        "player": build_game.digest(build / "AzurePlayer.exe"),
        "manifest": build_game.digest(output / "game_manifest.json"),
        "sources": {p.name: build_game.digest(p) for p in tools},
        "evidence": {name: build_game.digest(evidence / name) for name in logs},
    }


def record_publication(build, editor, output, evidence):
    proof = evidence / "publish-proof.json"
    inputs = publication_inputs(build, editor, output, evidence)
    if inputs["player"] != build_game.digest(output / "bin/AzurePlayer.exe"):
        raise ValueError("Published Player differs from the current build")
    proof.write_text(json.dumps(inputs, indent=2) + "\n", encoding="utf-8")
    return build_game.digest(proof)


def require_publication(build, editor, output, evidence, digest):
    proof = evidence / "publish-proof.json"
    if not digest or build_game.digest(proof) != digest:
        raise ValueError("Unexpected game publication checkpoint")
    expected = json.loads(proof.read_bytes())
    if expected != publication_inputs(build, editor, output, evidence):
        raise ValueError("Game publication inputs or evidence changed")

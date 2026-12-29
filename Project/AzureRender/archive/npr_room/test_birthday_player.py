"""Replay birthday entry, acknowledgement, persistence and protected profile data."""
import argparse
import json
from pathlib import Path

from reference_inventory import digest
from test_notes_player import playing
from test_unlock_room_player import save


def unavailable(call, target):
    try:
        call("input", domain="game-ui", event={"action": "click", "target": target})
    except AssertionError as error:
        details = error.args[0]
        assert details["code"] == "InvalidRequest" and details["message"] in (
            "Game UI target has no pointer interaction", "Game UI target is outside the viewport"), details
        return
    raise AssertionError(f"Expected inactive birthday control: {target}")


def verify(player, room, resources, output):
    project = room / "project.azureproject"
    output.mkdir()
    profile = output / "profile"
    gate = {}
    def ready(_, call):
        gate["call"] = call
    with playing(player, project, resources, profile, output / "set", on_ready=ready) as (click, _, type_text, screenshot):
        click("birthday-open")
        unavailable(gate["call"], "birthday-review")
        click("birthday-first")
        type_text("2")
        click("birthday-second")
        type_text("31")
        click("birthday-review", wait=3)
        unavailable(gate["call"], "birthday-submit")
        click("birthday-cancel")
        assert not list(profile.glob("project-*/save-profile-birthday.json"))
        click("birthday-review")
        screenshot("confirm.png")
        click("birthday-ack")
        click("birthday-submit")
        saved, = profile.glob("project-*/save-profile-birthday.json")
        stored = saved.read_bytes()
        assert json.loads(stored) == {"schemaVersion": 1, "payload": [1, 2, 29]}
        unavailable(gate["call"], "birthday-open")
    with playing(player, project, resources, profile, output / "reopened", on_ready=ready) as (_, _, _, screenshot):
        unavailable(gate["call"], "birthday-open")
        screenshot("saved.png")
    assert saved.read_bytes() == stored
    other = output / "protected-profile"
    save(other, project, "profile-birthday", [2, "future"])
    protected, = other.glob("project-*/save-profile-birthday.json")
    unchanged = protected.read_bytes()
    with playing(player, project, resources, other, output / "protected", on_ready=ready) as (click, _, _, _):
        click("birthday-open")
        for target in ("birthday-first", "birthday-review", "birthday-submit"):
            unavailable(gate["call"], target)
        click("birthday-cancel")
    assert protected.read_bytes() == unchanged
    for trial in ("set", "reopened", "protected"):
        log = (output / trial / "stderr.log").read_text(encoding="utf-8")
        assert "[warning][script]" not in log and "[error][script]" not in log
    report = dict(playerSHA256=digest(player), projectSHA256=digest(project), controllerSHA256=digest(room / "assets/pomodoro.lua"),
                  source=json.loads((room / "birthday-receipt.json").read_bytes()), processes=3,
                  input=[2, 31], stored=[2, 29], payloadProtected=True, reopenedSHA256=digest(saved),
                  confirmationFrameSHA256=digest(output / "set/confirm.png"), savedFrameSHA256=digest(output / "reopened/saved.png"))
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    verify(**vars(cli.parse_args()))

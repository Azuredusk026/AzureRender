"""Exercise the normal break controls and resume their three source replies after reopening."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.reference_inventory import digest
from test_choice_room_player import checkpoint
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


AWARD = "TALK_AFTER_WORK_COUNT"


def awards(profile):
    files = list(profile.glob("project-*/save-room-achievements.json"))
    return json.loads(files[0].read_bytes())["payload"] if files else [1, []]


def replay(player, resources, room, output, achievement_episode=None, exit_episode=None):
    output.mkdir()
    receipt = json.loads((room / "choice-receipt.json").read_bytes())
    report = dict(playerSHA256=digest(player), sourceInventorySHA256=receipt["storySHA256"],
                  productionControllerSHA256=digest(room / "assets/pomodoro.lua"), observed=[])
    selected = achievement_episode or exit_episode
    cases = (("pomodoro", selected),) if selected else (("pomodoro", 20), ("countup", 19))
    for mode, take in cases:
        folder = output / mode
        folder.mkdir()
        target = folder / "project"
        shutil.copytree(room / "assets", target / "assets", copy_function=copy_room_asset,
                        ignore=shutil.ignore_patterns(".azure"))
        project = target / "project.azureproject"
        shutil.copyfile(room / project.name, project)
        script = target / "assets/pomodoro.lua"
        body = script.read_text(encoding="utf-8")
        original = "workChoice = new_work_choice(nil, translate)"
        assert body.count(original) == 1
        chooser = f"function(limit) return limit and math.min(limit, {take}) or 0 end"
        script.write_text(body.replace(original, f"workChoice = new_work_choice({chooser}, translate)"),
                          encoding="utf-8", newline="\n")
        profile = folder / "profile"
        save(profile, project, "pomodoro-settings", [1, 25, 20, 2])
        save(profile, project, "timer-mode", [1, int(mode == "countup")])
        with playing(player, project, resources, profile, folder / "prompt") as (click, press, _, _):
            click("timer-toggle-button")
            time.sleep(2)
            if mode == "countup":
                click("timer-toggle-button")
            else:
                key, = json.loads(project.read_bytes())["runtime"]["input"]["timer-skip"]
                press(key, domain="game")
            deadline = time.monotonic() + 35
            while not list(profile.glob("project-*/save-work-conversation.json")):
                assert time.monotonic() < deadline, mode
                click("room-voice-talk", wait=12)
                time.sleep(.12)
            prompt = checkpoint(profile, 2)
            assert prompt == [1, take, 2, 0], (mode, prompt)
        episode = receipt["episodes"][take - 1]
        assert Path(episode["intro"]["asset"]).name in opened_voice(folder / "prompt")
        if achievement_episode:
            assert AWARD not in awards(profile)[1]
        branches = []
        for option, row in enumerate(episode["options"], 1):
            saved = folder / f"profile-{option}"
            shutil.copytree(profile, saved)
            baseline = awards(saved)
            if achievement_episode and option == 2:
                save(saved, project, "room-achievements", [2, ["future"]])
            if achievement_episode and option == 3:
                save(saved, project, "room-achievements", [1, [*baseline[1], AWARD]])
            trial = folder / f"option-{option}"
            if exit_episode and option == 3:
                slot, = saved.glob("project-*/save-work-conversation.json")
                prior = slot.read_bytes()
                with playing(player, project, resources, saved, folder / "interrupted") as (click, _, _, _):
                    assert checkpoint(saved, 2) == prompt
                    save(saved, project, "work-conversation", [2, "protected"])
                    protected = slot.read_bytes()
                    click(f"room-choice-option-{option}")
                    assert slot.read_bytes() == protected
                    slot.write_bytes(prior)
                assert checkpoint(saved, 3) == [1, take, 3, option]
            with playing(player, project, resources, saved, trial) as (click, _, _, _):
                if not (exit_episode and option == 3):
                    assert checkpoint(saved, 2) == prompt
                    click(f"room-choice-option-{option}")
                assert checkpoint(saved, 3) == [1, take, 3, option]
                if achievement_episode and option == 2:
                    assert checkpoint(saved, 0, timeout=35) == [1, 0, 0, 0, True]
                    assert awards(saved) == [2, ["future"]]
                else:
                    assert checkpoint(saved, 0, timeout=35) == [1, 0, 0, 0]
            if achievement_episode:
                if option == 2:
                    save(saved, project, "room-achievements", baseline)
                    with playing(player, project, resources, saved, folder / "recovery"):
                        deadline = time.monotonic() + 8
                        while checkpoint(saved, 0) != [1, 0, 0, 0]:
                            assert time.monotonic() < deadline
                            time.sleep(.1)
                    assert not opened_voice(folder / "recovery")
                assert awards(saved) == [1, [*baseline[1], AWARD]], awards(saved)
            assert opened_voice(trial) == [Path(row["response"]["asset"]).name]
            branches.append(dict(option=option, responseRow=row["response"]["row"], endRow=row["endRow"],
                                 audioGuid=row["response"]["audioGuid"]))
        for trial in [folder / "prompt", *(folder / f"option-{n}" for n in range(1, 4))]:
            errors = (trial / "stderr.log").read_text(encoding="utf-8")
            assert "[warning][script]" not in errors and "[error][script]" not in errors
        report["observed"].append(dict(mode=mode, group=episode["group"], row=episode["intro"]["row"],
                                       introAudioGuid=episode["intro"]["audioGuid"], branches=branches,
                                       restoredPrompt=prompt, testControllerSHA256=digest(script)))
        if exit_episode:
            report.update(exitRecoveredOption=3, coldRestoredCheckpoint=[1, take, 3, 3], protectedFuture=True)
        if achievement_episode:
            report.update(awarded=AWARD, protectedNewerSave=True, coldRetryWithoutAudio=True, grantedOnce=True)
        (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    mode = cli.add_mutually_exclusive_group()
    mode.add_argument("--achievement-episode", type=int, choices=range(1, 21))
    mode.add_argument("--exit-episode", type=int, choices=range(1, 21))
    args = cli.parse_args()
    replay(args.player, args.resources, args.room, args.output, args.achievement_episode, args.exit_episode)

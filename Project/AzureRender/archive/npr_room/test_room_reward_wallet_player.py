"""Exercise native work rewards and the Room cup shop on one saved profile."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil

from test_audio_gain import process_image, query_state, state_at, write_json
from test_notes_player import playing
from test_purchase_room_player import expect_hidden
from test_room_profile_player import copy_project
from test_story_player import slot, wait_for_slot


SIZE = (1280, 720)
SIMULATION_FPS = 30
GIFT = [1, 10000]
PRICE = 3000
OPTS = ("--fixed-frame-step", "--capture-fps", str(SIMULATION_FPS), "--set", "runtime.maxFrameRate=60")
LEDGER = [1, [["Cup_2A", PRICE]]]
UPGRADED = [1, "Cup_2A"]
DEFAULT = [1, "MugCup_1"]


def total_seconds(calendar):
    return sum(seconds for _, days in calendar[1] for _, seconds in days)


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def saves(profile):
    return {path.name: sha(path) for path in profile.glob("project-*/save-*.json")}


def balance(profile):
    first = slot(profile, "room-first-points")
    assert first == GIFT
    earned = slot(profile, "work-calendar")[2][2]
    purchases = slot(profile, "room-purchases")
    assert purchases is None or purchases == LEDGER, purchases
    spent = PRICE if purchases else 0
    return first[1] + earned - spent


def replay(player, project, resources, output, warm_cache, seed_profile):
    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = copy_project(project, output / "room", warm_cache)
    profile = output / "profile"
    shutil.copytree(seed_profile, profile, ignore=shutil.ignore_patterns(".save-*.lock"))
    identity = json.loads(project.read_bytes())["id"]
    assert [path.name for path in profile.glob("project-*")] == ["project-" + identity.encode("utf-8").hex()]
    seed = saves(seed_profile)
    assert seed and saves(profile) == seed
    assert slot(profile, "timer-mode") == [1, 1]
    story = slot(profile, "room-unlocks")
    assert story[1] == ["harbor-lights"]
    original_calendar = slot(profile, "work-calendar")
    assert original_calendar[0] == 2 and original_calendar[3] > 0, original_calendar
    assert slot(profile, "room-purchases") is None and slot(profile, "room-cup-layout") is None
    assert balance(profile) == 10000

    def ready(control):
        def capture(window, call):
            state_at(control, SIZE)(window, call)
            assert process_image(window.pid).samefile(player)
            control["framebuffer"] = json.loads(call("query", name="render.sampling"))["outputExtent"]
            assert control["framebuffer"] == list(SIZE), control["framebuffer"]
            assert query_state(call)["levelReference"] == "assets:/room.azurelevel"
        return capture

    def args(stage):
        return (*OPTS, "--runtime-report", str(output / (stage + "-runtime.json")))

    write_control, cold_control = {}, {}
    with playing(player, entry, resources, profile, output / "purchase",
                 on_ready=ready(write_control), player_args=args("purchase")) as (click, *_):
        call = write_control["call"]
        recovered = wait_for_slot(profile, "work-calendar", lambda value: value[3] == 0, 8)
        assert recovered[1] == original_calendar[1] and balance(profile) == 10000

        click("timer-toggle-button")
        for _ in range(8):
            call("wait-frames", frames=228, timeoutMs=18000)
        click("timer-toggle-button")
        paused = wait_for_slot(profile, "countup-session", lambda value: 60 <= value[1] < 66, 8)
        call("wait-frames", frames=36)
        assert slot(profile, "countup-session") == paused and balance(profile) == 10000
        click("timer-end-button")
        settled = wait_for_slot(profile, "work-calendar", lambda value: value[3] == 0 and value[2][2] == 10, 8)
        worked = total_seconds(settled) - total_seconds(recovered)
        assert 60 <= worked < 66 and balance(profile) == 10010, settled
        assert slot(profile, "countup-session") == [1, 0, paused[1]]
        settled_hash = saves(profile)["save-work-calendar.json"]
        click("timer-end-button")
        assert saves(profile)["save-work-calendar.json"] == settled_hash

        click("room-cup-shop-toggle")
        click("room-cup-offer")
        click("room-cup-confirm")
        assert slot(profile, "room-purchases") == LEDGER and slot(profile, "room-cup-layout") == UPGRADED
        assert balance(profile) == 7010
        click("room-cup-default-choice")
        assert slot(profile, "room-cup-layout") == DEFAULT
        click("room-cup-offer")
        expect_hidden(click, "room-cup-confirm")
        assert slot(profile, "room-cup-layout") == UPGRADED and balance(profile) == 7010

    after_purchase = saves(profile)
    assert after_purchase["save-work-calendar.json"] == settled_hash
    for name in ("room-first-points", "room-unlocks", "notes", "todo"):
        path = f"save-{name}.json"
        assert after_purchase[path] == seed[path], path
    write_json(output / "purchase-saves.json", after_purchase)

    with playing(player, entry, resources, profile, output / "cold",
                 on_ready=ready(cold_control), player_args=args("cold")) as (click, *_):
        assert cold_control["pid"] != write_control["pid"]
        assert saves(profile) == after_purchase and balance(profile) == 7010
        assert slot(profile, "room-cup-layout") == UPGRADED and slot(profile, "room-unlocks") == story
        click("room-cup-shop-toggle")
        click("opening-story-log", wait=8)
        assert saves(profile) == after_purchase

    assert saves(profile) == after_purchase and saves(seed_profile) == seed
    cache_payload = warm_cache.stat().st_size - 52
    for stage, control in (("purchase", write_control), ("cold", cold_control)):
        report = json.loads((output / (stage + "-runtime.json")).read_bytes())
        assert report["scene"] == "room" and not report["scriptErrors"] and not report["presentationErrors"], stage
        nodes = {node["id"]: node["visible"] for node in report["nodes"]}
        assert nodes["room-cup-purchased"] and not nodes["room-cup-default"], nodes
        stderr = (output / stage / "stderr.log").read_text(encoding="utf-8")
        assert f"Pipeline cache loaded: bytes={cache_payload}, state=loaded" in stderr
        control.update(cup="room-cup-purchased", warmCachePayloadBytes=cache_payload)
        del control["call"]
    result = {"playerSHA256": sha(player), "seedSaveSHA256": seed, "finalSaveSHA256": after_purchase,
              "clock": {"fixedFramesPerSecond": SIMULATION_FPS, "paused": paused, "creditedSeconds": worked},
              "recoveredCalendar": recovered, "settledCalendar": settled,
              "balances": [10000, 10010, 7010, 7010], "ledger": LEDGER, "equipment": UPGRADED,
              "chapterProgress": story, "purchase": write_control, "cold": cold_control, "cleanExits": 2}
    write_json(output / "reward-wallet-replay.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("player", "project", "resource-root", "output", "warm-cache", "seed-profile"):
        parser.add_argument("--" + argument, required=True, type=Path)
    args = parser.parse_args()
    result = replay(args.player.resolve(), args.project.resolve(), args.resource_root.resolve(),
                    args.output.resolve(), args.warm_cache.resolve(), args.seed_profile.resolve())
    print(json.dumps(result, ensure_ascii=True))

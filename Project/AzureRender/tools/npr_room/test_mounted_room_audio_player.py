"""Verify a registered music library through the production Room startup and UI."""

import argparse
from datetime import date, timedelta
import json
from pathlib import Path
import shutil
import sys

from tools.npr_room.reference_inventory import digest
from tools.npr_room.startup_chain_inventory import build_report
from tools.npr_room.test_unified_room_music import verify_mount

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import DUAL_PROBE, PROBE_KEY, process_image, query_state, state_at, write_json
from test_music_room_player import preferences
from test_notes_player import playing
from test_room_startup_player import replay as replay_startup
from test_room_profile_player import profile_hashes
from test_story_player import slot, wait_for_slot


def bind_crossfade(project, tracks):
    assets = project.parent / "assets"
    descriptor = json.loads(project.read_bytes())
    inputs = descriptor["runtime"]["input"]
    assert "audio-gain-probe" not in inputs and all(PROBE_KEY not in keys for keys in inputs.values())
    inputs["audio-gain-probe"] = [PROBE_KEY]

    level_path = assets / "room.azurelevel"
    level = json.loads(level_path.read_bytes())
    music, = (node for node in level["nodes"] if node["id"] == "room-music")
    fade = music["components"].pop("azure.audio-source")["data"]["gainFadeMs"]
    assert fade == 200
    bindings = ["room_music_crossfade_sources = {"]
    for index, track in enumerate(tracks):
        node = "music-crossfade-first" if index == 0 else (
            "music-crossfade-second" if index == len(tracks) - 1 else f"music-crossfade-track-{index + 1}")
        level["nodes"].append({"id": node, "components": {
            "azure.audio-source": {"type": "azure.audio-source", "version": 1,
                                   "data": {"asset": "assets:/" + track["asset"], "volume": 0, "gainFadeMs": fade}},
        }})
        bindings.append(f'    ["{track["uuid"]}"] = "{node}",')
    bindings.append("}")
    level["nodes"].append({"id": "audio-gain-observer", "components": {
        "azure.script": {"type": "azure.script", "version": 2,
                         "data": {"asset": "assets:/audio-gain-observer.lua"}},
    }})
    write_json(project, descriptor)
    write_json(level_path, level)
    (assets / "audio-gain-observer.lua").write_text(DUAL_PROBE, encoding="utf-8")
    with (assets / "room-music-catalog.lua").open("a", encoding="utf-8") as stream:
        stream.write("\n" + "\n".join(bindings) + "\n")


def sample_sources(profile, press):
    before = slot(profile, "music-crossfade-probe")
    press(PROBE_KEY, "game")
    _, first, last = wait_for_slot(profile, "music-crossfade-probe",
                                  lambda row: before is None or row[0] != before[0], 8)
    return [first, last]


def open_last_page(click):
    click("music-list")
    for _ in range(6):
        click("music-page-next")


def calendar_visit(click, today, tomorrow):
    def select(day):
        offset = (day.replace(day=1).weekday() + 1) % 7
        click(f"calendar-date-{offset + day.day}")

    click("timer-stats")
    select(today)
    if today.month != tomorrow.month:
        click("calendar-next-month")
    select(tomorrow)
    if today.month != tomorrow.month:
        click("calendar-prev-month")
    select(today)
    click("timer-stats")


def work_days(ledger):
    return {year + month_day: seconds for year, days in ledger[1] for month_day, seconds in days}


def calendar_record(click, type_text, query, profile):
    today = date.today()
    tomorrow = today + timedelta(days=1)
    initial = slot(profile, "work-calendar")
    click("todo-toggle")
    click("todo-list-new")
    click("todo-list-title")
    type_text("Room ledger")
    click("todo-task-new")
    click("todo-task-text")
    type_text("Calendar replay")
    click("todo-task-due")
    type_text(tomorrow.isoformat())
    click("todo-save")
    click("todo-task-complete")
    click("todo-toggle")
    todo = slot(profile, "todo")
    task, = (task for _, _, tasks in todo[2] for task in tasks if task[1] == "Calendar replay")
    day = today.strftime("%Y%m%d")
    assert task[1] == "Calendar replay" and task[2][:8] == day and task[3] == tomorrow.isoformat(), task
    if slot(profile, "timer-mode") != [1, 1]:
        click("timer-mode-button")
    click("timer-toggle-button")
    for _ in range(31):
        query("wait-frames", frames=40)
    click("timer-end-button")
    ledger = slot(profile, "work-calendar")
    assert ledger[0] == 2 and ledger[3] == 0, ledger
    prior_days, days = work_days(initial), work_days(ledger)
    delta = days.pop(day) - prior_days.pop(day, 0)
    points = ledger[2][2] - initial[2][2]
    assert days == prior_days and delta >= 60 and points >= 10, (delta, points, ledger)
    calendar_visit(click, today, tomorrow)
    return {"day": today.isoformat(), "due": tomorrow.isoformat(), "todo": todo, "ledger": ledger,
            "addedSeconds": delta, "addedPoints": points}


def replay(player, room, registered, recovery, source_inventory, resources, warm_cache, seed_profile, output):
    assert (player.parent.parent / "share/AzureRender/runtime-build.json").is_file()
    output.mkdir()
    project_dir = output / "room"
    source_receipt = verify_mount(room, registered, recovery, project_dir)
    catalog = source_receipt["tracks"]
    tracks = [track for track in catalog if not track["locked"]]
    assert len(tracks) == 42
    project = project_dir / "project.azureproject"
    cache = project_dir / ".azure/cache/vulkan" / warm_cache.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache)
    startup = replay_startup(player, project, output / "startup", resources,
                             expect_music=True, exercise_timer=False)
    bind_crossfade(project, tracks)
    route = build_report(recovery, source_inventory, project)
    write_json(output / "startup-chain.json", route)
    shutil.copyfile(warm_cache, cache)
    payload = warm_cache.stat().st_size - 52
    profile = output / "profile"
    input_profile = profile_hashes(seed_profile)
    assert input_profile and "save-music.json" not in input_profile
    shutil.copytree(seed_profile, profile, ignore=shutil.ignore_patterns("*.lock"))
    first, cold = {}, {}
    extent = (1280, 720)
    options = ("--fixed-frame-step", "--capture-fps", "20", "--set", "runtime.maxFrameRate=60")
    saved = [1, False, 45, False, False, False]

    def on_ready(control):
        def ready(window, call):
            state_at(control, extent)(window, call)
            assert process_image(window.pid).samefile(player)
            assert json.loads(call("query", name="render.sampling"))["outputExtent"] == list(extent)
            call("input", domain="game", event={"action": "focus", "focused": True})
            call("wait-frames", frames=2)
        return ready

    with playing(player, project, resources, profile, output / "initial",
                 on_ready=on_ready(first), player_args=options) as (click, press, type_text, _):
        assert query_state(first["call"])["audioStarts"] == 1
        click("music-toggle")
        open_last_page(click)
        before = sample_sources(profile, press)
        assert before[0][:2] == [.5, True] and before[1] == [0, False, 0], before
        click("music-select-6")
        overlap = sample_sources(profile, press)
        assert overlap[0][:2] == [0, True] and overlap[1][:2] == [.5, True], overlap
        assert overlap[0][2] > before[0][2] and overlap[1][2] > 0, overlap
        click("music-next")
        reverse = sample_sources(profile, press)
        assert reverse[0][:2] == [.5, True] and reverse[1][:2] == [0, True], reverse
        assert all(after[2] > prior[2] for after, prior in zip(reverse, overlap))
        assert query_state(first["call"])["audioStarts"] == 2
        click("music-play")
        paused = sample_sources(profile, press)
        first["call"]("wait-frames", frames=18)
        assert paused == sample_sources(profile, press) and not any(row[1] for row in paused)
        click("music-quiet")
        assert preferences(profile) == saved
        click("music-toggle")
        calendar = calendar_record(click, type_text, first["call"], profile)

    with playing(player, project, resources, profile, output / "cold",
                 on_ready=on_ready(cold), player_args=options) as (click, press, *_):
        assert cold["pid"] != first["pid"]
        assert preferences(profile) == saved and query_state(cold["call"])["audioStarts"] == 0
        assert slot(profile, "todo") == calendar["todo"] and slot(profile, "work-calendar") == calendar["ledger"]
        calendar_visit(click, date.fromisoformat(calendar["day"]), date.fromisoformat(calendar["due"]))
        click("music-toggle")
        click("music-play")
        open_last_page(click)
        click("music-select-6")
        restored = sample_sources(profile, press)
        assert restored[0][:2] == [0, True] and restored[1][1] and abs(restored[1][0] - .45) < 1e-6, restored
        assert query_state(cold["call"])["audioStarts"] == 2

    expected = [item.removeprefix("assets:/").removesuffix(".azurelevel") for item in route["candidate"]["levels"]]
    for phase in ("initial", "cold"):
        log = (output / phase / "stderr.log").read_text(encoding="utf-8")
        visits = [line.rsplit(": ", 1)[-1] for line in log.splitlines() if "Level committed: " in line]
        assert visits == expected[1:], visits
        assert f"Pipeline cache loaded: bytes={payload}, state=loaded" in log
        for track in (tracks[0], tracks[-1]):
            assert any(line.endswith(Path(track["asset"]).name) and "Streaming source:" in line
                       for line in log.splitlines()), track["uuid"]
    assert profile_hashes(seed_profile) == input_profile
    for track in catalog:
        assert digest(registered / "assets" / track["asset"]) == track["sha256"]
    result = {"playerSHA256": digest(player), "catalogSourceSHA256": source_receipt["sourceSHA256"],
              "registered": len(catalog), "available": len(tracks), "pages": 7, "sceneRoute": expected,
              "startupVisits": startup["visits"], "runtimeCommitted": visits, "locked": sum(track["locked"] for track in catalog),
              "actualPlayback": [1, 42], "fadeMs": 200, "firstOverlap": overlap, "reversedOverlap": reverse,
              "coldOverlap": restored, "coldPreferences": saved, "pids": [first["pid"], cold["pid"]],
              "calendar": calendar, "sourceProfileSHA256": input_profile, "verifiedMediaDigests": len(catalog),
              "warmCachePayloadBytes": payload, "cleanExits": 3}
    write_json(output / "verification.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    keys = ("player", "room", "registered", "recovery", "source-inventory", "resources", "warm-cache", "seed-profile", "output")
    for key in keys:
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(replay(*(getattr(args, key.replace("-", "_")).resolve() for key in keys)), ensure_ascii=True))

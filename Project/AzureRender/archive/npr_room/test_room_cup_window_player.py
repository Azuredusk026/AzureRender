"""Verify cup purchase, equipment and selected scenery on one Room save."""

import argparse
from contextlib import contextmanager
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys

from tools.bind_animation_actions import read_json
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_notes_player import playing
from tools.npr_room.test_room_layer_restart import LEVELS, stage

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_purchase_room_player import expect_hidden
from test_story_player import slot, wait_for_slot


CUP = ("room-cup-default", "room-cup-purchased")
SCENERY = ("room-window-open-sky", "room-window-coastal-horizon")
ANCHOR = "room-window-frame"
ROOM = LEVELS[-1]
TRACE_LIMIT = 1800
GRANT = [1, 10000]
PRICE = 3000
LEDGER = [1, [["Cup_2A", PRICE]]]
SELECTED = [1, "Cup_2A"]
DEFAULT = [1, "MugCup_1"]
COAST = [1, "coastal-horizon"]
SLOTS = ("room-first-points", "room-purchases", "room-cup-layout", "room-window-selection")


def save_hashes(profile):
    hashes = {}
    for name in SLOTS:
        path, = profile.glob(f"project-*/save-{name}.json")
        hashes[name] = digest(path)
    return hashes


def verify_balance(profile, spent):
    assert slot(profile, "room-first-points") == GRANT
    calendar = slot(profile, "work-calendar")
    earned = 0 if calendar is None else calendar[2][2]
    assert earned == 0, calendar
    saved = slot(profile, "room-purchases")
    assert saved == (LEDGER if spent else None), saved
    actual = sum(entry[1] for entry in saved[1]) if saved else 0
    assert actual == spent
    return earned + GRANT[1] - actual


@contextmanager
def session(player, resources, project, profile, directory, *, actions=(), trace_nodes=(), engine_resources=None):
    # The inputs live beside the output subdirectory prepared by playing().
    route = directory.with_suffix(".actions.json")
    request = directory.with_suffix(".pose.json")
    write(route, {"schemaVersion": 1, "actions": list(actions)})
    nodes = [{"id": name} for name in (ANCHOR, *CUP, *SCENERY)]
    write(request, {"frameLimit": TRACE_LIMIT, "nodes": [*nodes, *trace_nodes]})
    trace = request.parent / "pose-frames.jsonl"
    runtime = directory / "runtime.json"
    assert not trace.exists(), trace
    connection = {}

    def ready(_, call):
        connection["call"] = call

    overrides = {"AZURE_RENDER_POSE_TRACE": str(request),
                 "AZURERENDER_RESOURCE_ROOT": str(engine_resources or resources),
                 "PATH": str(resources) + os.pathsep + os.environ["PATH"]}
    previous = {key: os.environ.get(key) for key in overrides}
    os.environ.update(overrides)
    try:
        with playing(player, project, resources, profile, directory, level_reference=ROOM, on_ready=ready,
                     player_args=("--game-actions", str(route), "--runtime-report", str(runtime),
                                  "--fixed-frame-step", "--set", "runtime.maxFrameRate=60")) as (click, press, _, _):
            yield click, press, connection["call"]
    finally:
        for key, value in previous.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
    # The native recorder writes one fixed name next to the request.
    trace.rename(directory / trace.name)


def mark(call, observations, label, cup, scenery):
    call("wait-frames", frames=3)
    state = json.loads(call("query", name="game.state"))
    assert state["levelReference"] == ROOM and not state["loading"]
    assert not any(state[name] for name in ("loadError", "scriptErrors", "presentationErrors"))
    observations.append({"label": label, "frame": state["frame"], "cup": CUP[cup], "scenery": SCENERY[scenery]})


def verify_rendered(directory, observations):
    trace = directory / "pose-frames.jsonl"
    runtime = directory / "runtime.json"
    report = read_json(runtime)
    routes = report["routeFrames"]
    visits = tuple(dict.fromkeys(row["levelReference"] for row in routes))
    assert visits == LEVELS and report["scene"] == "room", visits
    assert report["levelRevision"] == 5 and report["uiDrawCalls"] > 0
    assert not report["scriptErrors"] and not report["presentationErrors"]
    assert all(not any(row[key] for key in ("loadError", "scriptErrors", "presentationErrors")) for row in routes)
    room = [row for row in routes if row["levelReference"] == ROOM]
    poses = [json.loads(line) for line in trace.read_bytes().splitlines()]
    assert 0 < len(poses) == len(room) < TRACE_LIMIT, (len(poses), len(room))
    assert all(index == row["frame"] and ANCHOR in row["nodes"] for index, row in enumerate(poses))
    by_frame = {row["frame"]: pose["nodes"] for row, pose in zip(room, poses, strict=True)}
    for observation in observations:
        same_phase = [by_frame[observation["frame"] - offset] for offset in (0, 1)]
        for nodes in same_phase:
            for field, names in (("cup", CUP), ("scenery", SCENERY)):
                visible = [name for name in names if name in nodes]
                assert visible == [observation[field]], (observation, visible)
        bounds = same_phase[0][observation["cup"]]["worldBounds"]
        assert all(math.isfinite(value) for value in bounds["min"] + bounds["max"])
        assert all(upper > lower for lower, upper in zip(bounds["min"], bounds["max"], strict=True))
        observation["cupBounds"] = bounds

    nodes = {node["id"]: node["visible"] for node in report["nodes"]}
    end = observations[-1]
    assert [name for name in CUP if nodes[name]] == [end["cup"]]
    assert [name for name in SCENERY if nodes[name]] == [end["scenery"]]
    log = "\n".join((directory / name).read_text(encoding="utf-8", errors="replace")
                    for name in ("stdout.log", "stderr.log"))
    assert "Allocator after unload: buffers=0 images=0" in log
    loaded = re.search(r"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+)", log)
    assert loaded, log[-3000:]
    return {
        "visits": visits, "observations": observations, "poseFrames": len(poses),
        "nativeUiDrawCalls": report["uiDrawCalls"], "gameInputEvents": report["replayedActions"],
        "cacheProfile": f"{int(loaded[2]):x}", "cacheLoadedBytes": int(loaded[1]),
        "runtimeReportSHA256": digest(runtime), "poseTraceSHA256": digest(trace),
        "cleanAllocatorExit": True,
    }


def buy_and_equip(player, resources, project, profile, directory):
    observations = []
    window_key, = read_json(project)["runtime"]["input"]["room-cycle-window-view"]
    with session(player, resources, project, profile, directory) as (click, press, call):
        wait_for_slot(profile, "room-first-points", lambda value: value == GRANT, wait=6)
        assert slot(profile, "room-cup-layout") is None and slot(profile, "room-window-selection") is None
        assert verify_balance(profile, 0) == 10000
        mark(call, observations, "initial", 0, 0)
        expect_hidden(click, "room-cup-offer")
        click("room-cup-shop-toggle")
        click("room-cup-offer")
        click("room-cup-cancel")
        expect_hidden(click, "room-cup-confirm")
        assert verify_balance(profile, 0) == 10000 and slot(profile, "room-cup-layout") is None
        mark(call, observations, "cancelled", 0, 0)
        click("room-cup-offer")
        click("room-cup-confirm")
        assert slot(profile, "room-cup-layout") == SELECTED and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "purchased", 1, 0)
        click("room-cup-default-choice")
        assert slot(profile, "room-cup-layout") == DEFAULT and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "defaultAgain", 0, 0)
        click("room-cup-offer")
        expect_hidden(click, "room-cup-confirm")
        assert slot(profile, "room-cup-layout") == SELECTED and verify_balance(profile, PRICE) == 7000
        mark(call, observations, "equippedAgain", 1, 0)
        click("room-cup-shop-toggle")
        call("input", domain="game", event={"action": "focus", "focused": True})
        press(window_key, domain="game")
        assert slot(profile, "room-window-selection") == COAST
        mark(call, observations, "coastalSaved", 1, 1)
    write(directory / "observations.json", observations)
    result = verify_rendered(directory, observations)
    assert result["gameInputEvents"] == 3, result["gameInputEvents"]
    return result


def reopen(player, resources, project, profile, directory, expected):
    observations = []
    with session(player, resources, project, profile, directory) as (_, _, call):
        assert save_hashes(profile) == expected
        assert slot(profile, "room-cup-layout") == SELECTED
        assert slot(profile, "room-window-selection") == COAST
        assert verify_balance(profile, PRICE) == 7000
        mark(call, observations, "coldRestored", 1, 1)
    write(directory / "observations.json", observations)
    assert save_hashes(profile) == expected
    result = verify_rendered(directory, observations)
    assert result["gameInputEvents"] == 0, result["gameInputEvents"]
    return result


def replay(player, project, resources, seed, output):
    output.mkdir()
    staged, inputs = stage(project, output / "room")
    cache = staged.parent / ".azure/cache/vulkan" / seed.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(seed, cache)
    seed_hash = digest(seed)
    assert digest(cache) == seed_hash
    player_hash = digest(player)
    profile = output / "profile"
    warm = buy_and_equip(player, resources, staged, profile, output / "purchase")
    assert warm["cacheLoadedBytes"] == seed.stat().st_size - 52
    after_purchase = digest(cache)
    cache_bytes_after_purchase = cache.stat().st_size
    saved = save_hashes(profile)
    cold = reopen(player, resources, staged, profile, output / "reopen", saved)
    assert cold["cacheLoadedBytes"] == cache_bytes_after_purchase - 52
    assert warm["cacheProfile"] == cold["cacheProfile"]
    assert warm["observations"][-1]["cupBounds"] == cold["observations"][0]["cupBounds"]
    assert digest(player) == player_hash and digest(seed) == seed_hash
    assert all(digest(source) == sha for source, sha in inputs.items())
    write(output / "source-inputs.json", {str(path): sha for path, sha in inputs.items()})
    evidence = {
        "playerSHA256": player_hash, "cacheSeedSHA256": seed_hash, "cacheAfterPurchaseSHA256": after_purchase,
        "cacheAfterReopenSHA256": digest(cache), "sharedSaveProfile": True, "saveSHA256": saved,
        "balanceBeforePurchase": 10000, "balanceAfterPurchase": 7000,
        "purchaseEntries": slot(profile, "room-purchases"), "cupSelection": slot(profile, "room-cup-layout"),
        "windowSelection": slot(profile, "room-window-selection"),
        "purchase": warm, "reopen": cold, "cleanAllocatorExits": 2,
    }
    write(output / "verification.json", evidence)
    print(json.dumps(evidence))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resources", "cache-seed", "output"):
        parser.add_argument("--" + name, type=lambda value: Path(value).resolve(), required=True)
    args = parser.parse_args()
    replay(args.player, args.project, args.resources, args.cache_seed, args.output)

"""Exercise the room toolbar and the generic Player exit action in native windows."""

import argparse
import json
from pathlib import Path
import shutil

from PIL import Image

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_joined_room_player import (
    ENDING_CUE, ENDING_TRACK, KEYBOARD_LAYOUTS, ledger_delta, opened_tracks, physical_client_pixels,
    snapshot, start_scene_order, wait_for,
)
from tools.npr_room.test_mainline_timer_player import save_report, slot, wait_for_slot
from test_notes_player import playing, saved
from tools.npr_room.test_notes_exit_player import make_fixture


def validate_layout(call, window, extent, player, project, output):
    from tools.npr_room.test_joined_room_player import process_image

    assert process_image(window.pid).samefile(player)
    assert window.extent() == json.loads(call("query", name="render.sampling"))["outputExtent"] == list(extent)
    return start_scene_order(project, output)


def control_pixels(path, region, colors):
    with Image.open(path) as image:
        left, top, right, bottom = region
        width, height = image.size
        patch = image.convert("RGB").crop((left if left >= 0 else width + left,
                                           top if top >= 0 else height + top,
                                           right if right > 0 else width + right,
                                           bottom if bottom > 0 else height + bottom))
        return sum(count for count, color in patch.getcolors(patch.width * patch.height) if color in colors)


BUTTON_COLORS = {(52, 67, 79), (80, 100, 114)}
TOOLBAR_REGION = (-280, -48, 0, 0)
EXIT_PANEL_REGION = (-230, -145, -15, -51)


def regression(player, resources, directory, cache):
    project = make_fixture(directory / "generic-project")
    rml = project.parent / "assets/notebook.rml"
    button = '<button id="fixture-exit" data-action="player-exit">Close Player</button>'
    rml.write_text(rml.read_text(encoding="utf-8").replace("</body>", button + "</body>"), encoding="utf-8")
    seed = project.parent / ".azure/cache/vulkan" / cache.name
    seed.parent.mkdir(parents=True)
    shutil.copyfile(cache, seed)
    assert seed.stat().st_nlink == 1
    profile = directory / "generic-profile"
    with playing(player, project, resources, profile, directory / "generic-exit", exit_target="fixture-exit") as (
        click, _, enter, _
    ):
        click("notes-toggle")
        click("note-text")
        enter("Saved by Player exit")
        assert not list(profile.glob("project-*/save-notes.json"))
    result = saved(profile)
    assert result == [1, 2, [[1, "New Page", "Saved by Player exit"]]]
    save_report(directory / "generic-exit.json", {"saved": result, "cleanExit": True})


def room_tools(player, project, resources, profile, output, extent):
    session = {}
    initial = snapshot(profile)
    label = f"Toolbar {output.name}"

    def ready(window, call):
        session.update(call=call, scenes=validate_layout(call, window, extent, player, project, output))
        assert snapshot(profile) == initial

    with physical_client_pixels(), playing(player, project, resources, profile, output, on_ready=ready,
            player_args=("--width", str(extent[0]), "--height", str(extent[1]), "--set", "runtime.maxFrameRate=60"),
            exit_target="room-exit-confirm") as (click, _, enter, capture):
        call = session["call"]
        click("notes-toggle")
        click("note-text")
        enter(label)
        toolbar_before = control_pixels(capture("toolbar-before-hide.png"), TOOLBAR_REGION, BUTTON_COLORS)
        click("room-ui-hide", wait=5)
        hidden_image = capture("toolbar-hidden.png")
        toolbar_hidden = control_pixels(hidden_image, TOOLBAR_REGION, BUTTON_COLORS)
        assert toolbar_before > 100 and toolbar_hidden < toolbar_before / 10, (toolbar_before, toolbar_hidden)
        click("room-ui-restore")
        click("note-text")
        click("notes-toggle")
        wait_for_slot(profile, "notes", lambda row: any(label in page[2] for page in row[2]), 10)
        click("room-exit-open")
        panel_colors = {(25, 35, 44)}
        panel_open = control_pixels(capture("toolbar-confirm-open.png"), EXIT_PANEL_REGION, panel_colors)
        click("room-exit-dismiss")
        panel_dismissed = control_pixels(capture("toolbar-confirm-dismissed.png"), EXIT_PANEL_REGION, panel_colors)
        click("room-exit-open")
        click("room-exit-cancel")
        panel_canceled = control_pixels(capture("toolbar-confirm-canceled.png"), EXIT_PANEL_REGION, panel_colors)
        assert panel_open > 100 and max(panel_canceled, panel_dismissed) < panel_open / 10, (
            panel_open, panel_dismissed, panel_canceled)
        if slot(profile, "timer-mode") != [1, 1]:
            click("timer-mode-button")
        click("timer-toggle-button")
        click("room-ui-hide")
        call("wait-frames", frames=220, timeoutMs=12000)
        click("room-ui-restore")
        click("timer-end-button")
        completed = wait_for_slot(profile, "work-calendar", lambda row: row[3] == 0
                                  and ledger_delta(initial["work-calendar"], row) > 3, 12)
        click("room-exit-open")
        confirmation = digest(capture("toolbar-confirmation.png"))
    assert snapshot(profile)["room-unlocks"] == initial["room-unlocks"]
    return {"extent": list(extent), "scenes": session["scenes"], "hidden": digest(hidden_image),
            "toolbarPixels": [toolbar_before, toolbar_hidden], "confirmation": confirmation,
            "confirmationPixels": [panel_open, panel_dismissed, panel_canceled],
            "workSeconds": ledger_delta(initial["work-calendar"], completed), "cleanExit": True}


def cold(player, project, resources, profile, output, *, observation=None):
    observed, existing = {}, snapshot(profile)

    def ready(window, call):
        observed.update(call=call, scenes=validate_layout(call, window, (1920, 1080), player, project, output))
        assert snapshot(profile) == existing

    with physical_client_pixels(), playing(player, project, resources, profile, output, on_ready=ready,
            player_args=("--width", "1920", "--height", "1080")) as (click, _, _, _):
        click("music-toggle")
        click("music-list")
        for _ in range(5):
            click("music-page-next")
        call = observed["call"]
        before = json.loads(call("query", name="game.state"))["audioStarts"]
        click("music-select-5", wait=5)
        wait_for(lambda: ENDING_TRACK in opened_tracks(output))
        after = json.loads(call("query", name="game.state"))["audioStarts"]
        assert after == before + 1 and Path(ENDING_CUE).stem not in opened_tracks(output)
        if observation is not None:
            observed["trackObservation"] = observation(call)
    assert snapshot(profile) == existing
    return {"extent": [1920, 1080], "scenes": observed["scenes"], "track": ENDING_TRACK,
            "playback": [before, after], "preservedSlots": sorted(existing), "cleanExit": True,
            **({"trackObservation": observed["trackObservation"]} if observation is not None else {})}


def verify(directory, heights, attempt, generic, cold_boot):
    player, resources = directory / "runtime/bin/AzurePlayer.exe", directory / "resources"
    project, profile = directory / "room/project.azureproject", directory / "profile"
    if generic:
        cache, = (project.parent / ".azure/cache/vulkan").glob("*.azpc")
        regression(player, resources, directory, cache)
    for extent in KEYBOARD_LAYOUTS:
        height = extent[1]
        if height in heights:
            output = directory / f"{attempt}-{height}"
            report = room_tools(player, project, resources, profile, output, extent)
            save_report(directory / f"{attempt}-{height}.json", report)
    if cold_boot:
        save_report(directory / f"{attempt}-cold.json",
                    cold(player, project, resources, profile, directory / f"{attempt}-cold"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    parser.add_argument("--height", nargs="*", type=int, choices=(720, 800, 1080), default=(720, 800, 1080))
    parser.add_argument("--attempt", default="toolbar")
    parser.add_argument("--generic", action="store_true")
    parser.add_argument("--cold", action="store_true")
    args = parser.parse_args()
    assert args.attempt == Path(args.attempt).name and args.attempt not in (".", "..")
    verify(args.managed.resolve(), args.height, args.attempt, args.generic, args.cold)

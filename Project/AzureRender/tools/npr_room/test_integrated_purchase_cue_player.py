"""Verify the room purchase uses an optional feedback sound."""
import argparse
from contextlib import contextmanager
import json
from pathlib import Path

from test_ambient_room_player import opened_ambient, preferences
from test_integrated_story_voice_player import tone
from test_notes_player import playing
from test_purchase_room_player import expect_hidden
from test_story_player import slot
from test_story_signal_room_player import entry
from test_unlock_room_player import save
from tools.npr_room.reference_inventory import digest

CUE = "purchase-cue-probe.wav"


@contextmanager
def bad_cue(assets):
    path = assets / CUE
    metadata = path.with_name(path.name + ".azmeta")
    if metadata.exists():
        raise FileExistsError(metadata)
    with path.open("xb") as stream:
        stream.write(tone()[:16])
    try:
        yield
    finally:
        path.unlink()
        metadata.unlink(missing_ok=True)


def bind_cue(_, scene, __):
    node, = (node for node in scene["nodes"] if node["id"] == "room-buy-item")
    node["components"]["azure.audio-source"]["data"]["asset"] = "assets:/" + CUE
    return {}


def select(click, identifier):
    click("ambient-toggle", wait=8)
    for _ in range(3):
        click("ambient-page-next")
    click(f"ambient-select-{identifier}")


def replay(player, room, resources, output):
    output.mkdir()
    profile = output / "profile"
    assets = room / "assets"
    receipt = json.loads((room / "purchase-room-receipt.json").read_bytes())
    identifier = receipt["ambientOffers"]["City"]
    price = receipt["environmentPrices"]["City"]
    assert identifier == 25
    ledger = [1, [["City", price]]]
    funds = [2, [], [12, 0, price + 1000], 0]
    ambience = json.loads((room / "ambient-receipt.json").read_bytes())
    source, = (sound["uuid"] for sound in ambience["sounds"] if sound["id"] == identifier)
    program = (assets / "pomodoro.lua").read_text(encoding="utf-8")

    with bad_cue(assets), entry(room, None, program, tag="purchase-cue-probe",
                              additional_room=bind_cue) as (project, level):
        save(profile, project, "room-unlocks", [1, ["tutorial_01", "main_01"], [], []])
        save(profile, project, "work-calendar", funds)
        params = {"level_reference": level, "expected_presentation_errors": ("Truncated WAV container",)}
        with playing(player, project, resources, profile, output / "purchase", **params) as (click, _, _, capture):
            select(click, identifier)
            assert slot(profile, "room-purchases") is None
            click("ambient-purchase-confirm")
            assert slot(profile, "room-purchases") == ledger
            assert preferences(profile) == [1, [[identifier, 50, False]]]
            assert slot(profile, "work-calendar") == funds
            expect_hidden(click, "ambient-purchase-confirm")
            click("ambient-quiet")
            assert preferences(profile) == [1, [[identifier, 45, False]]]
            capture("purchased.png")

        with playing(player, project, resources, profile, output / "restart", **params) as (click, _, _, capture):
            select(click, identifier)
            expect_hidden(click, "ambient-purchase-confirm")
            assert slot(profile, "room-purchases") == ledger
            assert preferences(profile) == [1, [[identifier, 45, False]]]
            assert slot(profile, "work-calendar") == funds
            click("ambient-select-29")
            expect_hidden(click, "ambient-purchase-confirm")
            capture("reopened.png")

    for phase in ("purchase", "restart"):
        assert opened_ambient(output / phase) == [source]
    assert "Truncated WAV container" in (output / "purchase/stderr.log").read_text(encoding="utf-8")
    report = {
        "playerSHA256": digest(player), "controllerSHA256": digest(assets / "ambient.lua"),
        "purchaseReceiptSHA256": digest(room / "purchase-room-receipt.json"),
        "purchase": ledger, "remainingPoints": funds[2][2] - price, "restoredAmbient": preferences(profile),
        "noDuplicatePurchase": True, "moreExpensiveOfferUnavailable": True,
        "independentPlayers": 2, "cleanAllocatorExits": 2,
        "captureSHA256": {name: digest(output / name) for name in ("purchase/purchased.png", "restart/reopened.png")},
    }
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    replay(args.player, args.room, args.resources, args.output)

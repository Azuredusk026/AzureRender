"""Check the registered room library from the current project entry."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import sys
from uuid import UUID

from tools.npr_room.build_music_room import MUSIC_MASTER, mount_registered_music
from tools.npr_room.skinned_mesh_export import UnityScene


sys.path.insert(0, str(Path(__file__).resolve().parent))


def verify_mount(room, registered, recovery, output):
    receipt = json.loads((registered / "music-receipt.json").read_bytes())
    tracks = receipt["tracks"]
    master = UnityScene(recovery / MUSIC_MASTER).read(11400000)["AudioCollection"]
    assert [(row["uuid"], row["locked"]) for row in tracks] == [
        (str(UUID(row["UUID"])), bool(row["IsManualUnlock"])) for row in master
    ]
    assert len(tracks) == 43
    assert [row["displayTitle"] for row in tracks if row["locked"]] == ["Without You"]

    mount_registered_music(room, registered, output)
    original = json.loads((room / "project.azureproject").read_bytes())
    project = json.loads((output / "project.azureproject").read_bytes())
    assert project["id"] == original["id"] and project["startupScene"] == original["startupScene"]
    actions = project["runtime"]["input"]
    assert all(actions[key] == value for key, value in original["runtime"]["input"].items())
    assert sum(key.startswith("music-select-") for key in actions) == 42
    for row in tracks:
        source = registered / "assets" / row["asset"]
        linked = output / "assets" / row["asset"]
        assert os.path.samefile(source, linked)
        registered_meta = source.with_suffix(source.suffix + ".azmeta")
        linked_meta = linked.with_suffix(linked.suffix + ".azmeta")
        assert not os.path.samefile(registered_meta, linked_meta)
        assert registered_meta.read_bytes() == linked_meta.read_bytes()
        meta = json.loads(linked_meta.read_bytes())
        assert meta["id"] == row["uuid"] and meta["settings"]["retainSourceSnapshot"] is False
    config = (output / "assets/music.lua").read_text(encoding="utf-8")
    assert all((row["uuid"] in config) != row["locked"] for row in tracks)
    return receipt


def verify_player(player, project, resources, output, tracks):
    from test_music_room_player import opened_tracks, preferences
    from test_notes_player import playing

    profile = output / "profile"
    output.mkdir()
    with playing(player, project, resources, profile, output / "write") as (click, _, _, _):
        click("room-cup-shop-toggle")
        click("room-cup-offer")
        click("room-cup-cancel")
        click("timer-stats")
        click("timer-stats")
        click("music-toggle")
        click("music-list")
        click("music-select-2")
        click("music-quiet")
        click("music-play")
        assert preferences(profile) == [1, False, 45, False, False, False]
    with playing(player, project, resources, profile, output / "reopen") as (click, _, _, _):
        click("music-toggle")
        click("music-loud")
        assert preferences(profile) == [1, False, 50, False, False, False]
    decoded = opened_tracks(output / "write")
    expected = [row["uuid"] for row in tracks if not row["locked"]][:2]
    assert decoded == expected and not opened_tracks(output / "reopen"), decoded
    return {"decoded": decoded, "coldPreferencesAfterLoud": preferences(profile)}


def verify_public(room, output):
    from test_original_music_player import fixture

    original = output / "public-original"
    fixture(original, room / "assets/music.lua")
    (original / "assets/music").mkdir()
    tracks = []
    for number in (1, 2):
        identity = str(UUID(int=number))
        asset = "music/" + identity + ".wav"
        source = original / "assets" / asset
        shutil.copyfile(original / "assets" / f"tone-{number}.wav", source)
        source.with_suffix(".wav.azmeta").write_text(json.dumps({
            "schemaVersion": 1, "id": identity, "settings": {"retainSourceSnapshot": False},
        }), encoding="utf-8")
        tracks.append({"uuid": identity, "asset": asset, "displayTitle": f"Original {number}",
                       "displayCredit": "Fixture", "locked": False, "frames": 96000, "sampleRate": 48000})
    (original / "music-receipt.json").write_text(json.dumps({
        "schemaVersion": 1, "sourceSHA256": None, "tracks": tracks,
    }), encoding="utf-8")
    target = output / "public-room"
    result = mount_registered_music(room, original, target)
    descriptor = json.loads((target / "project.azureproject").read_bytes())
    actions = descriptor["runtime"]["input"]
    assert result["available"] == 2
    assert [key for key in actions if key.startswith("music-select-")] == ["music-select-1", "music-select-2"]
    assert all(os.path.samefile(original / "assets" / track["asset"], target / "assets" / track["asset"])
               for track in tracks)
    return result["available"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("room", "registered", "recovery", "output", "player", "resources"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    receipt = verify_mount(args.room, args.registered, args.recovery, args.output / "room")
    public_tracks = verify_public(args.room, args.output)
    result = verify_player(args.player, args.output / "room/project.azureproject", args.resources,
                           args.output / "native", receipt["tracks"])
    result["receiptSHA256"] = sha256((args.registered / "music-receipt.json").read_bytes()).hexdigest()
    result["registered"] = len(receipt["tracks"])
    result["playable"] = sum(not row["locked"] for row in receipt["tracks"])
    result["publicFixtureTracks"] = public_tracks
    (args.output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result))

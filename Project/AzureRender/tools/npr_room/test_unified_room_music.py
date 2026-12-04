"""Check the registered room library from the current project entry."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import sys
from uuid import UUID

from tools.npr_room.build_music_room import MUSIC_MASTER, mount_registered_music, music_source_name
from tools.npr_room.skinned_mesh_export import UnityScene


sys.path.insert(0, str(Path(__file__).resolve().parent))


def verify_standard(room):
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    assert descriptor["startupScene"] == "assets:/boot.azurelevel"
    assert "music-toggle" in descriptor["runtime"]["input"], "The tracked project must register music input"
    assert sum(key.startswith("music-select-") for key in descriptor["runtime"]["input"]) == 6
    level = json.loads((room / "assets/room.azurelevel").read_bytes())
    controller, = (node for node in level["nodes"] if node["id"] == "room-music")
    assert controller["components"]["azure.script"]["data"]["librarySet"] == "assets:/room-music.azlualibs"
    assert "azure.audio-source" in controller["components"]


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
    for name in ("project.azureproject", "assets/timer.rml",
                 "assets/music.lua", "assets/room-music.azlualibs"):
        assert (room / name).read_bytes() == (output / name).read_bytes(), name
    original_room = json.loads((room / "assets/room.azurelevel").read_bytes())
    mounted = json.loads((output / "assets/room.azurelevel").read_bytes())
    controller, = (node for node in original_room["nodes"] if node["id"] == "room-music")
    del controller["components"]["azure.audio-source"]
    expected = {music_source_name(row["uuid"]) for row in tracks}
    actual = {node["id"]: node["components"]["azure.audio-source"]["data"] for node in mounted["nodes"]
              if node["id"] in expected}
    assert actual.keys() == expected and all(data == {"asset": "", "volume": 0, "gainFadeMs": 200}
                                            for data in actual.values())
    mounted["nodes"] = [node for node in mounted["nodes"] if node["id"] not in expected]
    assert mounted == original_room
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
    config = (output / "assets/room-music-catalog.lua").read_text(encoding="utf-8")
    assert all(row["uuid"] in config for row in tracks)
    mounted_receipt = json.loads((output / "music-receipt.json").read_bytes())
    assert [row.get("unlockChapter") for row in mounted_receipt["tracks"] if row["locked"]] == ["main_32"]
    return mounted_receipt


def verify_public(player, project, resources, output):
    from test_music_room_player import preferences
    from test_notes_player import playing

    profile = output / "profile"
    output.mkdir()
    with playing(player, project, resources, profile, output / "write", 2) as (click, _, _, _):
        click("room-cup-shop-toggle")
        click("room-cup-offer")
        click("room-cup-cancel")
        click("timer-stats")
        click("timer-stats")
        click("music-toggle")
        click("music-play")
        click("music-list")
        click("music-select-2")
        click("music-quiet")
        click("music-play")
        assert preferences(profile) == [1, False, 45, False, False, False]
    with playing(player, project, resources, profile, output / "reopen", 0) as (click, _, _, _):
        click("music-toggle")
        click("music-loud")
        assert preferences(profile) == [1, False, 50, False, False, False]
    logged = (output / "write/stderr.log").read_text(encoding="utf-8").splitlines()
    decoded = [Path(line.split("Decoded source: ", 1)[1]).stem for line in logged
               if "Decoded source: " in line and "original-room-" in line]
    assert decoded == ["original-room-01", "original-room-02"], decoded
    return {"decoded": decoded, "coldPreferencesAfterLoud": preferences(profile)}


def verify_private(player, project, resources, output, tracks):
    from test_music_room_player import opened_tracks
    from test_notes_player import playing

    profile = output / "profile"
    output.mkdir()
    launch = output / "page-seven"
    with playing(player, project, resources, profile, launch, 2) as (click, _, _, _):
        click("music-toggle")
        click("music-list")
        for _ in range(7):
            click("music-page-next")
        click("music-select-6")
    streamed = opened_tracks(launch)
    playable = [row["uuid"] for row in tracks if not row["locked"]]
    assert streamed == [playable[0], playable[-1]], streamed
    return streamed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    for key in ("registered", "recovery", "output", "player", "resources"):
        parser.add_argument("--" + key, type=Path)
    parser.add_argument("--check-standard", action="store_true")
    args = parser.parse_args()
    verify_standard(args.room)
    if args.check_standard:
        sys.exit(0)
    if not all((args.registered, args.recovery, args.output, args.player, args.resources)):
        parser.error("The full check requires --registered, --recovery, --output, --player and --resources")
    receipt = verify_mount(args.room, args.registered, args.recovery, args.output / "room")
    result = verify_public(args.player, args.room / "project.azureproject", args.resources, args.output / "public")
    result["privateStreams"] = verify_private(args.player, args.output / "room/project.azureproject",
                                               args.resources, args.output / "private", receipt["tracks"])
    result["receiptSHA256"] = sha256((args.registered / "music-receipt.json").read_bytes()).hexdigest()
    result["registered"] = len(receipt["tracks"])
    result["playable"] = sum(not row["locked"] for row in receipt["tracks"])
    (args.output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result))

"""Check the production room music assembly and a normally earned catalog unlock."""

import argparse
import json
from pathlib import Path
import shutil
import sys
import wave

from tools.npr_room.build_music_room import stage_playlist
from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_unified_room_music import verify_mount

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, query_state, write_json
from test_mounted_room_audio_player import add_music_observer, open_last_page, sample_sources
from test_music_room_player import opened_tracks, preferences
from test_notes_player import playing
from test_story_player import slot, wait_for_slot


def prepare_cache(project, cache_input):
    target = project.parent / ".azure/cache/vulkan" / cache_input.name
    target.parent.mkdir(parents=True)
    shutil.copyfile(cache_input, target)


def verify_private(player, project, tracks, resources, output):
    output.mkdir()
    profile = output / "profile"
    source = {}
    pids = []

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        source["call"] = call
        pids.append(window.pid)
        call("input", domain="game", event={"action": "focus", "focused": True})

    available = [track for track in tracks if not track["locked"]]
    assert len(tracks) == 43 and len(available) == 42
    with playing(player, project, resources, profile, output / "opened",
                 expected_audio_starts=2, on_ready=ready) as (click, press, *_):
        assert query_state(source["call"])["audioStarts"] == 1
        click("music-toggle")
        open_last_page(click)
        baseline = sample_sources(profile, press)
        assert baseline[0][:2] == [.5, True] and baseline[1] == [0, False, 0], baseline
        click("music-select-6")
        overlap = sample_sources(profile, press)
        assert overlap[0][:2] == [0, True] and overlap[1][:2] == [.5, True], overlap
        assert overlap[0][2] > baseline[0][2] and overlap[1][2] > 0, overlap
        click("music-next")
        reversal = sample_sources(profile, press)
        assert reversal[0][:2] == [.5, True] and reversal[1][:2] == [0, True], reversal
        assert all(after[2] > prior[2] for after, prior in zip(reversal, overlap))
        click("music-quiet")
        click("music-play")
        assert preferences(profile) == [1, False, 45, False, False, False]
        assert slot(profile, "room-unlocks") is None
    assert opened_tracks(output / "opened") == [available[0]["uuid"], available[-1]["uuid"]]
    with playing(player, project, resources, profile, output / "cold", 0, on_ready=ready) as (click, *_):
        assert preferences(profile) == [1, False, 45, False, False, False]
        click("music-toggle")
        open_last_page(click)
        assert slot(profile, "room-unlocks") is None
    assert len(set(pids)) == 2
    return {"catalogEntries": 43, "availableEntries": 42, "pages": 7, "sourcesBefore": baseline,
            "sourcesDuring": overlap, "sourcesAfterReverse": reversal, "decodedIds": opened_tracks(output / "opened"),
            "coldAudioStarts": 0, "coldPreferences": preferences(profile), "cleanExits": 2}


def public_project(room, output):
    names = ("original-room-01.wav", "original-room-02.wav")
    identities = ("b4bd458c-6838-4025-a7a5-a937dc48be01", "8f3684e9-fe0a-4a31-bbba-d02d4433900b")
    clips = []
    for identity, name, title in zip(identities, names, ("First Light", "Evening Notes")):
        input_file = room / "assets/music" / name
        with wave.open(str(input_file), "rb") as source:
            frames, rate = source.getnframes(), source.getframerate()
        clips.append({"uuid": identity, "title": title, "credit": "Room project",
                      "displayTitle": title, "displayCredit": "Room project", "locked": False,
                      "asset": f"music/{identity}.wav", "frames": frames, "sampleRate": rate,
                      "sha256": digest(input_file)})
    clips[1].update(locked=True, unlockChapter="harbor-lights")

    def register(assets):
        for clip, name in zip(clips, names):
            path = assets / clip["asset"]
            shutil.copyfile(room / "assets/music" / name, path)

    stage_playlist(room, output, {"schemaVersion": 1, "sourceSHA256": digest(room / "project.azureproject"),
                                  "tracks": clips}, register)
    return output / "project.azureproject"


def verify_public(player, project, resources, output):
    output.mkdir()
    profile = output / "profile"
    with playing(player, project, resources, profile, output / "opened", 2) as (click, *_):
        click("music-toggle")
        click("music-list")
        try:
            click("music-select-2")
        except AssertionError as error:
            assert any(message in str(error) for message in (
                "Game UI target is outside the viewport", "Game UI target has no pointer interaction")), error
        else:
            raise AssertionError("Uncompleted story track was selectable")
        click("music-toggle")
        assert slot(profile, "room-unlocks") is None
        click("opening-story-start", wait=5)
        click("opening-story-option-1", wait=6)
        progress = wait_for_slot(profile, "room-unlocks", lambda row: row[1] == ["harbor-lights"], 10)
        click("music-toggle", wait=5)
        click("music-select-2", wait=5)
        click("music-play")
        assert slot(profile, "room-unlocks") == progress
    save, = profile.glob("project-*/save-room-unlocks.json")
    saved = digest(save)
    with playing(player, project, resources, profile, output / "cold", 1) as (click, *_):
        assert digest(save) == saved
        click("music-toggle")
        click("music-list")
        click("music-select-2", wait=4)
        assert slot(profile, "room-unlocks") == progress
    assert digest(save) == saved
    return {"arc": "harbor-lights", "availableBefore": 1, "availableAfter": 2, "writtenOnce": True,
            "coldActivated": True, "unchangedChapterSaveSHA256": saved, "cleanExits": 2}


def replay(player, room, registered, recovery, resources, cache, output):
    output.mkdir()
    mounted = output / "registered"
    catalog = verify_mount(room, registered, recovery, mounted)
    tracks = catalog["tracks"]
    available = [row for row in tracks if not row["locked"]]
    project = mounted / "project.azureproject"
    add_music_observer(project, available)
    prepare_cache(project, cache)
    actual = verify_private(player, project, tracks, resources, output / "private")
    authored = public_project(room, output / "authored")
    prepare_cache(authored, cache)
    public = verify_public(player, authored, resources, output / "public")
    report = {"playerSHA256": digest(player), "private": actual, "public": public}
    write_json(output / "verification.json", report)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    arguments = ("player", "room", "registered", "recovery", "resources", "cache", "output")
    for name in arguments:
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(replay(*(getattr(args, name).resolve() for name in arguments))))

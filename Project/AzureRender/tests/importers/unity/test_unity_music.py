import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))


def sample():
    header = b"OggS" + bytes(24) + b"\x01vorbis" + bytes(4) + b"\x02" + struct.pack("<I", 48000)
    return header + b"OggS\x00\x04" + struct.pack("<Q", 96000) + bytes(14)


class MusicBindingTests(unittest.TestCase):
    def test_project_tracks_follow_master_order_ignore_locked_rows_and_reuse_bytes(self):
        from unity_music import music_options
        project = Mock()
        project.resolve.return_value = Path("Audio/clip.ogg")
        project.read.return_value = sample()
        rows = [{"IsManualUnlock": "1", "Title": "Locked"},
                {"IsManualUnlock": "0", "Title": "Morning  <size=14.5>& Sun </size>",
                 "Credit": "<size=16>A</size>", "AudioClip": {"guid": "a"*32}},
                {"Title": "Sunset", "Credit": "B", "AudioClip": {"guid": "a"*32}}]
        master = [{"name": "Tracks", "objects": [{"data": {"List": rows}}]}]
        config = {"music": {"master": "Tracks", "collection": "List", "source": "4", "trigger": "3",
                            "title": "5", "artist": "6", "heading": "Songs", "pageSize": 1}}
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            options = music_options(project, master, out, config)
            self.assertNotIn("menus", config)
            self.assertEqual(options["initialText"], {"5": "Morning & Sun", "6": "A"})
            self.assertEqual([row["title"] for row in options["tracks"]], ["Morning & Sun", "Sunset"])
            self.assertEqual(options["tracks"][0]["seconds"], 2.0)
            self.assertEqual(len(list(out.glob("*.ogg"))), 1)
            self.assertEqual([item["op"] for item in options["menus"][0]["items"]], ["track", "track", "page", "page"])
            self.assertEqual(project.read.call_count, 2)
            self.assertNotIn("Locked", json.dumps(options))

    def test_single_source_remains_stopped_until_requested_and_rebinds_cleanly(self):
        from unity_music import mount_music
        nodes = [{"id": "canvas"}]
        options = {"tracks": [{"asset": "assets:/audio.ogg"}], "music": {"volume": .23}}
        mount_music(nodes, options)
        mount_music(nodes, options)
        self.assertEqual(len(nodes), 2)
        data = nodes[-1]["components"]["azure.audio-source"]["data"]
        self.assertFalse(data["autoplay"])
        self.assertEqual(data["asset"], "assets:/audio.ogg")
        self.assertEqual(data["volume"], .23)
        self.assertFalse(data["loop"])
        with self.assertRaisesRegex(ValueError, "occupied"):
            mount_music([{"id": nodes[-1]["id"]}], options)

    def test_playlist_rejects_invalid_vorbis_and_missing_catalog(self):
        from unity_music import music_options, vorbis_seconds
        with self.assertRaises(ValueError):
            vorbis_seconds(b"not audio")
        with self.assertRaises(ValueError):
            vorbis_seconds(sample()[:-28])
        with self.assertRaises(ValueError):
            music_options(None, [], Path("."), {"music": {"master": "Absent", "collection": "List"}})


if __name__ == "__main__":
    unittest.main()

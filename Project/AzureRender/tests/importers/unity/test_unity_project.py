import json
import tempfile
import unittest
from pathlib import Path
import sys

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_project import export_project_data


class UnityProjectDataTests(unittest.TestCase):
    def test_exports_scene_audio_and_master_data_table(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "Unity"
            assets = root / "Assets"
            assets.mkdir(parents=True)
            (assets / "Boot.unity").write_text("--- !u!1 &1\nGameObject:\n  m_Name: Boot\n", encoding="utf8")
            (assets / "Boot.unity.meta").write_text("fileFormatVersion: 2\nguid: 11111111111111111111111111111111\n", encoding="utf8")
            audio = assets / "Audio" / "Music"
            audio.mkdir(parents=True)
            (audio / "theme.ogg").write_bytes(b"ogg")
            (audio / "theme.ogg.meta").write_text("fileFormatVersion: 2\nguid: 22222222222222222222222222222222\n", encoding="utf8")
            master = assets / "App" / "MasterData"
            master.mkdir(parents=True)
            (master / "Game.asset").write_text("--- !u!114 &1\nMonoBehaviour:\n  m_Name: Game\n  value: 7\n", encoding="utf8")
            (master / "Game.asset.meta").write_text("fileFormatVersion: 2\nguid: 33333333333333333333333333333333\n", encoding="utf8")
            output = Path(directory) / "out"
            manifest = export_project_data(root, output)
            self.assertEqual(len(manifest["scenes"]), 1)
            self.assertEqual(manifest["transitionCount"], 0)
            self.assertEqual(manifest["audioCount"], 1)
            self.assertEqual(manifest["masterDataCount"], 1)
            table = json.loads((output / "project-data.azluadata").read_text(encoding="utf8"))
            self.assertEqual(table["schemaVersion"], 1)
            self.assertEqual(table["value"]["audio"][0]["role"], "music")
            self.assertEqual(table["value"]["masterData"][0]["objects"][0]["data"]["value"], "7")


if __name__ == "__main__":
    unittest.main()

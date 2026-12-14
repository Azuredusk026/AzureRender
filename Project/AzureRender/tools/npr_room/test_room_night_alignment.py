import json
import unittest
from pathlib import Path

from tools.npr_room.room_night_alignment import HAIR, SKIN, digest, hair_response, skin_response


class AlignmentTests(unittest.TestCase):
    def test_directional_hair_changes_only_scene_composition(self):
        profile = dict(styleParameters=[1, 1, 0, 0], nprDiffuse=dict(lightingInputs="host-scene-radiance"))
        profile["class"] = "generic"
        doc = dict(surface=dict(materials=[dict(extras=dict(azureRenderMaterial=profile))]))
        result = hair_response(json.dumps(doc))
        self.assertEqual(result, hair_response(result))
        profile["nprDiffuse"]["sceneBands"] = dict(schemaVersion=1, minimum=0, maximum=1,
                                                    unlitMix=0, additionalWeight=1)
        self.assertEqual(json.loads(result), doc)
        profile["nprDiffuse"]["sceneBands"]["unlitMix"] = .2
        with self.assertRaises(ValueError):
            hair_response(json.dumps(doc))

    def test_shared_response_matches_measured_bytes(self):
        files = json.loads(Path(__file__).with_name("room-night-alignment.json").read_bytes())["files"]
        prefix = "room-visual-surfaces/"
        self.assertEqual(digest(skin_response()), files[prefix+SKIN.replace("-", "")+".png"]["after"])
        self.assertIn(prefix+HAIR.replace("-", "")+".azurematerial", files)

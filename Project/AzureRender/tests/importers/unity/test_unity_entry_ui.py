"""The native trace must demonstrate activation, two independent speech cues and a clean exit."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest
from hashlib import sha256
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from entry_ui_evidence import audit, validate_activations, validate_samples


class EntryProbe(unittest.TestCase):
    def test_activations_must_match_ready_targets_document_and_revision(self):
        rows = [dict(asset="a", document="splash"), dict(asset="b", document="story")]
        observed = [dict(rows[0], frames=7, ready="b", revision=1), dict(rows[1], revision=2)]
        validate_activations(rows, observed)
        for patch in (dict(frames=0), dict(revision=2), dict(ready="a"), dict(document="story")):
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                validate_activations(rows, [dict(observed[0], **patch), observed[1]])
        with self.assertRaises(ValueError):
            validate_activations(rows, observed[:1])

    def test_room_restores_motion_sky_and_audio(self):
        def sound(asset, seconds):
            return dict(asset=asset, playing=seconds>0, seconds=seconds)

        plan = dict(voices=["a","b"], song="tune", preview=14, sky=3, idle=7, state="Read")
        steps = [dict(voice=sound("a",.15), music=sound("tune",1), sky=14),
                 dict(voice=sound("b",.15), music=sound("tune",2), sky=14)]
        steps.extend([dict(voice=sound("b",0), music=sound("tune",t), sky=3, clip=7, state="Read")
                      for t in (4,5)])
        validate_samples(plan, steps)
        for index, patch in ((1,dict(voice=sound("a",.2))), (0,dict(voice=sound("a",0))),
                             (3,dict(music=sound("tune",1))), (2,dict(sky=14)), (2,dict(clip=3)),
                             (3,dict(state="Other")), (3,dict(voice=sound("b",1)))):
            changed = deepcopy(steps)
            changed[index].update(patch)
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                validate_samples(plan, changed)

    def test_archived_evidence_checks_text_hash_click_count_and_absence_of_extra_input(self):
        line = "dialogue"
        stage = dict(document="doc", asset="scene")
        steps = [dict(id="caption", op="until", expect=line), dict(id="more", op="click", action="next")]
        result = dict(chapter="chapter", cursor=3, active=1, revision=4, resources={"image": "abc"},
                      actions=1, stages=[dict(stage, revision=5)], steps=[
                          dict(id="caption", op="until", actions=[], value=sha256(line.encode()).hexdigest()),
                          dict(id="more", op="click", actions=["next"])])
        spec = dict(stages=[stage], steps=steps)
        plan = dict(chapter="chapter", cursor=3)
        with TemporaryDirectory() as tmp, patch("entry_ui_evidence.prepare", return_value=(
                spec, plan, result["resources"])), patch("entry_ui_evidence.validate_samples"):
            root = Path(tmp)
            host = root/"runner"
            for name, path in (("manifest", root/"unity-import.json"), ("executable", host)):
                path.write_bytes(name.encode())
                result[name] = sha256(name.encode()).hexdigest()
            audit(root, host, result)
            for index, delta in ((0, dict(value=line)), (1, dict(actions=["next","next"])),
                                 (0, dict(actions=["next"])), (1, dict(id="elsewhere"))):
                bad = deepcopy(result)
                bad["steps"][index].update(delta)
                with self.assertRaises(ValueError):
                    audit(root, host, bad)
            host.write_bytes(b"changed")
            with self.assertRaises(ValueError):
                audit(root, host, result)

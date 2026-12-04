import tempfile
from pathlib import Path
import unittest

from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_face_probe import collect_sources


def state(guid):
    return {"m_Name": "Same label", "m_Motion": {"fileID": 7400000, "guid": guid}}


def transition(parameter_value, state_id):
    return {"m_DstState": {"fileID": state_id}, "m_HasFixedDuration": 1, "m_HasExitTime": 0,
            "m_TransitionDuration": .25, "m_Conditions": [
                {"m_ConditionEvent": "Facial", "m_ConditionMode": 6, "m_EventTreshold": parameter_value},
            ]}


class CompleteFaceRoutes(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        directory = self.root / "Assets/AnimationClip"
        directory.mkdir(parents=True)
        self.paths = {"neutral": "Assets/AnimationClip/first.anim", "grin": "Assets/AnimationClip/second.anim"}
        for guid, path in self.paths.items():
            (self.root / path).write_text(guid, encoding="utf-8")
        self.graph = {
            "source": "Assets/AnimatorController/fixture.controller", "sourceSHA256": "0" * 64,
            "layers": [{"m_Name": "Facial", "m_StateMachine": {"fileID": 120}}],
            "machines": {"120": {"m_ChildStates": [{"m_State": {"fileID": identity}} for identity in (131, 823)],
                                 "m_AnyStateTransitions": [{"fileID": identity} for identity in (42, 43)]}},
            "states": {"131": state("neutral"), "823": state("grin")},
            "stateTransitions": {"42": transition(0, 131), "43": transition(9, 823)},
            "externalAssets": {guid: [path] for guid, path in self.paths.items()},
        }

    def test_complete_routes_keep_distinct_serialized_identities(self):
        files, routes = collect_sources(self.root, self.graph, None, ("Facial",))
        self.assertEqual({row["stateFileID"] for row in routes.values()}, {"131", "823"})
        self.assertEqual(routes[9]["source"], self.paths["grin"])
        self.assertEqual(files[self.paths["grin"]], digest(self.root / self.paths["grin"]))
        self.assertEqual(routes[0]["source"], self.paths["neutral"])
        subset, subset_routes = collect_sources(self.root, self.graph, {9}, ("Facial",))
        self.assertEqual(subset_routes, {9: {"name": "Same label", "blend": .25}})
        self.assertNotIn(self.paths["neutral"], subset)

    def test_complete_routes_require_unique_parameters_and_all_states(self):
        edges = self.graph["machines"]["120"]["m_AnyStateTransitions"]
        removed = edges.pop()
        with self.assertRaisesRegex(ValueError, "no source parameter route"):
            collect_sources(self.root, self.graph, None, ("Facial",))
        edges.append(removed)
        self.graph["stateTransitions"]["43"] = transition(0, 823)
        with self.assertRaisesRegex(ValueError, "Ambiguous facial parameter"):
            collect_sources(self.root, self.graph, None, ("Facial",))


if __name__ == "__main__":
    unittest.main()

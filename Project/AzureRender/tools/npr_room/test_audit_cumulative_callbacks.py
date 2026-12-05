"""Regression fixtures for source event identity and effect evidence."""
import unittest

from tools.npr_room.audit_cumulative_callbacks import audit_events


def record(ordinal, classification="bound-effect-unverified"):
    return {"clip": 4, "source": "fixture", "name": "Cup", "ordinal": ordinal,
            "seconds": 0.3, "sourceSeconds": 0.4, "intParameter": 1, "floatParameter": 0.0,
            "data": None, "objectReferenceParameter": {"fileID": 0}, "messageOptions": 0,
            "classification": classification}


def observation(ordinal, outcome, detail=False, following=False):
    event = ["Cup", "fixture", ordinal, 0.4, 1, 0.0, "", False, '{"fileID":0}', 0,
             "cue", 0.316, 0.3, 4]
    return [28, 4, event, outcome, detail, following]


class AuditTest(unittest.TestCase):
    def test_audio_dispatch_and_progress_are_independent(self):
        source = [record(ordinal) for ordinal in range(3)]
        rows = [observation(0, "audio-start-queued", "cup", 0.031),
                observation(1, "audio-start-queued", "cup", 0),
                observation(2, "already-playing", "cup", 0.1)]
        summary = audit_events(source, rows)
        self.assertEqual(summary["classification"], {"effect-confirmed": 1, "bound-effect-unverified": 2})
        self.assertEqual(summary["verifiedEffects"], {"audio-playback": 1})
        self.assertEqual(summary["targetMatches"], 3)

    def test_pending_dispatch_and_prior_proof_remain_separate(self):
        source = [record(0, "binding-pending"), record(1, "binding-pending"), record(2, "source-definition-missing")]
        rows = [observation(0, "unbound"), observation(1, "unbound"), observation(2, "source-method-missing")]
        report = audit_events(source, rows, {(4, "fixture", 1): "prior-player"})
        self.assertEqual(report["classification"], {"binding-pending": 1, "effect-confirmed": 1,
                                                   "source-definition-missing": 1})
        self.assertEqual(report["targetMatches"], 1)
        self.assertEqual(report["events"][1]["priorProof"], "prior-player")

    def test_runtime_payload_mismatch_and_unplanned_state(self):
        row = observation(0, "prop-visibility", [[["shown", True]], [["hidden", False]]])
        row[1] = 3
        report = audit_events([record(0)], [row])
        self.assertEqual(report["targetMatches"], 0)
        self.assertEqual(report["unplannedObservationCount"], 1)
        row[1] = 4
        row[2][4] = 99
        with self.assertRaisesRegex(ValueError, "payload"):
            audit_events([record(0)], [row])

    def test_visibility_and_chair_require_registered_evidence(self):
        records = [record(ordinal) for ordinal in range(4)]
        replay = [observation(0, "prop-visibility", [[["shown", True]], [["hidden", False]]]),
                  observation(1, "prop-visibility", [[["shown", False]], []]),
                  observation(2, "chair", "Sit"), observation(3, "chair", "Sit", "Sit")]
        self.assertEqual(audit_events(records, replay)["verifiedEffects"],
                         {"visible-component-state": 1, "chair-state-retained": 1})
    def test_ice_and_continuing_audio_have_separate_evidence(self):
        records = [record(0, "binding-pending"), record(1), record(2, "binding-pending")]
        replay = [observation(0, "ice-audio-start-queued", "ice", 0.027),
                  observation(1, "already-playing", "cup", 0.42) + [0.37],
                  observation(2, "drink-state-changed", [5, 4, True])]
        report = audit_events(records, replay)
        self.assertEqual(report["verifiedEffects"], {"audio-playback": 1})
        self.assertEqual(report["verifiedSuppressions"], {"audio-continued-without-restart": 1})
        self.assertEqual(report["partialEffects"], {"drink-amount-state": 1})
        self.assertEqual(report["classification"], {"effect-confirmed": 1, "bound-effect-unverified": 1,
                                                   "bound-partial-effect": 1})

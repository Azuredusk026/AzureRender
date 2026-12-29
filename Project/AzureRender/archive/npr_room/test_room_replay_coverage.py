from copy import deepcopy
from pathlib import Path
import tempfile
import unittest

from .room_replay_coverage import (CALLS, COLLECTION, DESKTOP, FAREWELLS, FIELDS, TIMER_SOUNDS, attach_calls,
                                   attach_collection, attach_desktop, attach_timer_sounds, receipt)

ACCEPTANCE = Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room"


def collection_rows(data):
    rows = {}
    for batch in data["batches"]:
        for name, action, cost, source, image in batch["items"]:
            rule = dict(policy="purchase" if cost else "scenario" if source else "always")
            if cost:
                rule["cost"] = cost
            if source:
                rule["scenario"] = source
            rows[name] = dict(preconditions=rule, evidence=[])
    return rows


def call_rows(data):
    story, pools, commands = {}, {}, {}
    for trial in data["trials"]:
        for kind in ("arrival", "farewell"):
            if kind not in trial:
                continue
            entry = trial[kind]
            row, name = entry["row"], entry["group"]
            commands[row] = dict(ScenarioGroupID=name, Command="0")
            category, conditions = "", {}
            if kind == "arrival":
                index = entry["pool"]
                pool = pools.setdefault(index, dict(episodes=[None] * 30, scenario=index))
                pool["episodes"][entry["episode"] - 1] = name
                conditions["arrivalScenario"] = index
            else:
                category = FAREWELLS[entry["pool"]]
            story[name] = dict(source=dict(commandRows=[row], category=category), preconditions=conditions, evidence=[])
    return (story, [pools.get(i) for i in range(1, max(pools) + 1)],
            [commands.get(i) for i in range(max(commands) + 1)])


class RoomReplayTests(unittest.TestCase):
    def test_timer_choices_require_playback_and_an_unedited_restart(self):
        data = receipt(ACCEPTANCE, TIMER_SOUNDS)
        settings = {"TimerSoundSettingData": {"evidence": []}}
        attach_timer_sounds(settings, data, data["sourceSHA256"])
        for field in ("stopped", "edited", "other-profile", "missing"):
            invalid = deepcopy(data)
            again = invalid["reopen"]
            if field == "stopped":
                again["cues"]["rest"]["position"] = 0
            if field == "edited":
                again["clicks"].append("timer-sound-start-3")
            if field == "other-profile":
                again["slot"] = "b" * 64
            if field == "missing":
                del invalid["initial"]["cues"]["work"]
            with self.subTest(field=field), self.assertRaises(ValueError):
                attach_timer_sounds(settings, invalid, data["sourceSHA256"])
        self.assertEqual(len(settings["TimerSoundSettingData"]["evidence"]), 1)

    def test_mixer_restores_unchanged_preferences_and_keeps_playing_under_mute(self):
        data = receipt(ACCEPTANCE, DESKTOP)
        rows = {k: dict(evidence=[]) for k in FIELDS}
        attach_desktop(rows, data, data["sourceSHA256"])
        self.assertTrue(all(len(row["evidence"]) == 1 for row in rows.values()))
        for mutate in (
            lambda a, b: b.update(slot="a" * 64),
            lambda a, b: b.update(sync=False),
            lambda a, b: b["probes"][-1]["settings"][2].__setitem__(0, 20),
            lambda a, b: a["probes"][3].update(position={}),
            lambda a, b: a["clicks"].remove("music-quiet"),
        ):
            wrong = deepcopy(data)
            mutate(*wrong["trials"])
            with self.assertRaises(ValueError):
                attach_desktop(rows, wrong, data["sourceSHA256"])
            self.assertTrue(all(len(row["evidence"]) == 1 for row in rows.values()))

    def test_signed_file_accepts_only_newline_normalization(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            path = root / COLLECTION
            path.parent.mkdir(parents=True)
            path.write_bytes((ACCEPTANCE / COLLECTION).read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
            self.assertEqual(receipt(root, COLLECTION), receipt(ACCEPTANCE, COLLECTION))
            path.write_bytes(path.read_bytes() + b" ")
            with self.assertRaises(ValueError):
                receipt(root, COLLECTION)

    def test_full_selector_and_blocked_purchases(self):
        data = receipt(ACCEPTANCE, COLLECTION)
        rows = collection_rows(data)
        self.assertEqual(len(rows), 99)
        attach_collection(rows, data, data["unlockSHA256"])
        self.assertTrue(all(len(r["evidence"]) == 1 for r in rows.values()))
        self.assertEqual(sum("rejectionTask" in r["evidence"][0] for r in rows.values()), 9)
        self.assertEqual(sum(b["spent"] for b in data["batches"]), 1864500)

    def test_partial_or_unrelated_purchases_never_give_credit(self):
        ref = receipt(ACCEPTANCE, COLLECTION)
        for mutate in (
            lambda b: b["batches"][-1]["items"].pop(),
            lambda b: b["batches"][-1]["items"][-1].__setitem__(3, "wrong"),
            lambda b: b["batches"][-1]["items"][-1].__setitem__(4, b["batches"][-1]["items"][0][4]),
            lambda b: b["batches"][-1].update(spent=3),
            lambda b: b["batches"][-1].update(reopenTask=b["batches"][0]["task"]),
            lambda b: b["batches"][-1]["equipped"].pop(),
            lambda b: b["rejection"]["rejected"].update(Headphone_2="furnish-cup-2"),
            lambda b: b["rejection"]["proofs"].update(runtime="missing"),
        ):
            data, rows = deepcopy(ref), collection_rows(ref)
            mutate(data)
            with self.assertRaises(ValueError):
                attach_collection(rows, data, ref["unlockSHA256"])
            self.assertFalse(any(r["evidence"] for r in rows.values()))

    def test_greetings_and_farewells_need_their_actual_row_and_group(self):
        data = receipt(ACCEPTANCE, CALLS)
        story, pools, commands = call_rows(data)
        attach_calls(story, data, data["storySHA256"], pools, commands)
        self.assertEqual(sum(len(v["evidence"]) for v in story.values()),
                         sum(1 + int("farewell" in t) for t in data["trials"]))
        for mutate in (lambda t: t[-1]["arrival"].update(episode=0),
                       lambda t: t[-1]["arrival"].update(row=0),
                       lambda t: t[-1].update(task=t[0]["task"]),
                       lambda t: next(x["farewell"] for x in t if "farewell" in x).update(closed=0)):
            wrong = deepcopy(data)
            story, pools, commands = call_rows(data)
            mutate(wrong["trials"])
            with self.assertRaises(ValueError):
                attach_calls(story, wrong, data["storySHA256"], pools, commands)
            self.assertFalse(any(r["evidence"] for r in story.values()))

"""Credit scoped Room checks only after validating each complete replay receipt."""

import hashlib
import json
import re

from .room_decoration_catalog import CATALOG_PIN
from .room_parity_audit import require


COLLECTION = "evidence/2026-12-26/collection.json"
CALLS = "evidence/2026-12-26/salutations.json"
DESKTOP = "evidence/2026-12-26/desktop.json"
TIMER_SOUNDS = "evidence/2026-12-26/timer-sounds.json"
REVIEWED_TIMER_MEDIA = "ae5327a8eb0b492f1b79261cf13de4f2379e69ea86adeb8f127746509b7d6e48"
FIELDS = ("TimeFormat", "MasterVolumeInfo", "MusicVolumeInfo", "SystemSEVolumeInfo", "VoiceVolumeInfo",
          "AmbientBGMVolumeInfo", "AmbientSEVolumeInfo", "TimerSEVolumeInfo")
RECEIPTS = {
    TIMER_SOUNDS: "3761b37766c66bfa67e79fd16a8a41ab91bef595927419c64fc1d6f09f36b6c5",
    DESKTOP: "066df256e2b8d0e6f81502674dc98fcdc4af1b10006a10a6a74458db9fa11f28",
    COLLECTION: "4ef49ea0d0b1f000bc141e9a16ff9c844a72a94735bfa723bd6cbaae00f10bd6",
    CALLS: "f8f396a8b59571345e8ffa223a6adfccb7f1fc37b81bc793ead7b21df394f17a",
}
BATCHES = {"desks": (28, 25, 117500), "move": (24, 22, 94000), "heads": (22, 17, 111000),
           "extras": (25, 14, 1542000)}
FAREWELLS = {"short": "GameShortTimeEnd", "normal": "GameEnd", "long": "GameLongTimeEnd"}


def receipt(folder, name):
    raw = (folder / name).read_bytes().replace(b"\r\n", b"\n")
    require(hashlib.sha256(raw).hexdigest() == RECEIPTS[name], f"Unreviewed Player evidence: {name}")
    data = json.loads(raw)
    require(data["schemaVersion"] == 1, "Unsupported replay schema")
    return data


def hashes(*values):
    require(all(isinstance(v, str) and re.fullmatch("[0-9a-f]{64}", v) for v in values),
            "Missing replay or asset hash")


def attach_collection(items, data, identity):
    require(data["catalogSHA256"] == CATALOG_PIN and data["unlockSHA256"] == identity
            and data["fields"] == ["name", "action", "cost", "requires", "imageSHA256"]
            and [b["id"] for b in data["batches"]] == list(BATCHES), "Collection catalog mismatch")
    pending, actions, jobs = {}, set(), set()
    for batch in data["batches"]:
        count, purchases, total = BATCHES[batch["id"]]
        hashes(batch["projectSHA256"], batch["playerSHA256"], batch["snapshots"])
        worn = batch["equipped"]
        slots = 7 if batch["id"] in ("desks", "move") else 10
        require(len(worn) == len(set(worn)) == slots and set(worn) <= items.keys() | {"Off_Badge", "Off_MusicBox"},
                "Invalid outfit on reopen")
        require(set(batch["unchangedSlots"]) == {"room-furniture", "room-purchases"},
                "Missing profile comparison")
        hashes(*batch["unchangedSlots"].values())
        for key, task in (("trial", batch["task"]), ("reopen", batch["reopenTask"])):
            part = batch[key]
            hashes(*(part[k] for k in ("validation", "runtime", "log", "actions")))
            require(type(task) is int and task > 0 and task not in jobs and part["elapsed"] > 0
                    and part["clicks"] >= part["captures"] >= (count if key == "trial" else 1),
                    "Missing actions or duplicate Player task")
            jobs.add(task)
        require(batch["task"] < batch["reopenTask"] and len(batch["items"]) == count
                and batch["purchases"] == purchases == sum(item[2] > 0 for item in batch["items"])
                and batch["spent"] == total == sum(item[2] for item in batch["items"]), "Invalid purchase total")
        captures = set()
        for name, action, cost, condition, image in batch["items"]:
            hashes(image)
            require(name in items and name not in pending and action not in actions and image not in captures
                    and re.fullmatch(r"(furnish-[a-z]+-[a-z0-9]+|book-layout-[1-5]|picture-book-on)", action),
                    "Unexpected or duplicate decoration evidence")
            rule = items[name]["preconditions"]
            require(type(cost) is int and cost == rule.get("cost", 0) and condition == rule.get("scenario")
                    and rule["policy"] == ("purchase" if cost else "scenario" if condition else "always"),
                    f"Source price or scenario differs for {name}")
            actions.add(action)
            captures.add(image)
            pending[name] = dict(level="player-partial", record=COLLECTION, batch=batch["id"],
                                 task=batch["task"], reopenTask=batch["reopenTask"], selection=action,
                                 scope="Menu, appearance and source cost. Reopen verifies each batch's final outfit.")
    require(pending.keys() == items.keys(), "Incomplete decoration evidence")
    rejection = data["rejection"]
    hashes(rejection["snapshots"], *(rejection["proofs"][k] for k in ("digest", "actions", "validation", "runtime", "log")))
    require(rejection["task"] not in jobs and rejection["unchanged"] == len(rejection["rejected"]) == 9
            and all(k in pending and pending[k]["selection"] == control
                    and items[k]["preconditions"]["policy"] in ("purchase", "scenario")
                    for k, control in rejection["rejected"].items()), "Invalid locked or unaffordable item test")
    for name, proof in pending.items():
        if name in rejection["rejected"]:
            proof["rejectionTask"] = rejection["task"]
        items[name]["evidence"].append(proof)
        items[name]["engineGap"] = "Verify story grants from fresh progression and each appearance against the original"


def attach_calls(story, data, identity, pools, commands):
    require(data["storySHA256"] == identity and data["trials"], "Greeting source inventory mismatch")
    tasks, pending = set(), []
    for trial in data["trials"]:
        task = trial["task"]
        require(type(task) is int and task > 0 and task not in tasks, "Duplicate greeting trial")
        tasks.add(task)
        hashes(*(trial[k] for k in ("projectSHA256", "logSHA256", "drawsSHA256", "validationSHA256")))
        for kind in ("arrival", "farewell"):
            if kind == "farewell" and kind not in trial:
                continue
            sample = trial[kind]
            key, index = sample["group"], sample["row"]
            hashes(sample["voiceSHA256"])
            require(key in story and type(index) is int and 0 <= index < len(commands)
                    and isinstance(commands[index], dict) and commands[index].get("ScenarioGroupID") == key
                    and commands[index].get("Command") == "0"
                    and index in story[key]["source"]["commandRows"], "Mismatched dialogue row")
            if kind == "arrival":
                slot, episode = sample["pool"], sample["episode"]
                require(type(slot) is int and 0 < slot <= len(pools), "Unknown greeting pool")
                pool = pools[slot - 1]
                require(isinstance(pool, dict) and type(episode) is int and 0 < episode <= len(pool["episodes"])
                        and pool["episodes"][episode - 1] == key
                        and story[key]["preconditions"]["arrivalScenario"] == pool["scenario"], "Wrong greeting draw")
                scope = "Entry draw, stored remainder and matching voice decode"
            else:
                require(FAREWELLS.get(sample["pool"]) == story[key]["source"]["category"]
                        and 0 < sample["first"] <= sample["last"] <= sample["closed"] < sample["safetyLimit"]
                        and sample["matchedFrames"] > 0, "Unverified farewell or Player shutdown")
                scope = "Exit action, observed voice, animation and shutdown before frame limit"
            pending.append((key, dict(level="player-partial", record=CALLS, task=task, row=index, scope=scope)))
    for key, proof in pending:
        story[key]["evidence"].append(proof)


def attach_timer_sounds(preferences, data, identity):
    first, reopen = data["initial"], data["reopen"]
    require(data["sourceSHA256"] == identity and data["media"] == REVIEWED_TIMER_MEDIA
            and data["setting"] == [1, [2, 50, 0, 3, 50, 0], [3, 50, 0, 2, 50, 0]]
            and all(first[k] == reopen[k] for k in ("slot", "preview", "player"))
            and 0 < first["task"] < reopen["task"] and not first["sync"] and reopen["sync"],
            "Timer settings or persisted profile differs")
    countup = {"counting": "timer-start-c", "rest": "timer-finish-b"}
    steps = dict(pomodorostart="timer-start-b", pomodorofinish="timer-finish-c", countupstart="timer-start-c",
                 countupfinish="timer-finish-b", work="timer-start-b", pause="timer-pause", stop="timer-finish-c",
                 **countup)
    for trial, probes, count in ((first, steps, 15), (reopen, countup, 5)):
        hashes(trial["preview"], trial["player"], trial["slot"], *trial["images"].values(),
               *(trial["proofs"][k] for k in ("runtime.json", "validation.json", "steps.json", "before.json", "player.log")))
        require(len(trial["images"]) == count and probes.keys() == trial["cues"].keys()
                and trial["clicks"].count("timer-sound-toggle") == 2, "Incomplete timer sound trial")
        for name, source in probes.items():
            cue = trial["cues"][name]
            require(cue["node"] == source and 0 < cue["position"] < 10
                    and cue["target"] == (.25 if name == "pause" else .125), "Unexpected timer playback")
    require({"timer-sound-pomodoro", "timer-sound-countup", "timer-sound-start-2", "timer-sound-start-3",
             "timer-sound-finish-2", "timer-sound-finish-3"} <= set(first["clicks"])
            and not any(k.startswith(("timer-sound-start-", "timer-sound-finish-")) for k in reopen["clicks"]),
            "Missing selection or edits on reopen")
    preferences["TimerSoundSettingData"]["evidence"].append(dict(
        level="player-partial", record=TIMER_SOUNDS, task=first["task"], reopenTask=reopen["task"],
        scope="Four alternate sounds, native playback, pause, independent modes and unmodified restart"))


def attach_desktop(preferences, data, identity):
    require(data["sourceSHA256"] == identity and data["channels"] == [0, 44, 6, 24, 38, 38, 3]
            and set(FIELDS) <= preferences.keys(), "Desktop setting inventory mismatch")
    initial, reopen = data["trials"]
    walkthrough = data["walkthrough"]
    require(reopen["sync"] is True and initial["slot"] == reopen["slot"]
            and initial["task"] < reopen["task"] and "settings-format" not in reopen["clicks"],
            "Settings were not restored in the second Player process")
    hashes(initial["slot"])
    for row, count in ((initial, 11), (reopen, 5), (walkthrough, 20)):
        hashes(row["preview"], row["player"], *(row["proofs"][k] for k in
               ("runtime.json", "player.log", "validation.json", "steps.json", "before.json")), *row["images"].values())
        require(row["preview"] == initial["preview"] and row["player"] == initial["player"]
                and len(row["images"]) == count, "Incomplete desktop captures")
    require(walkthrough["route"] == [f"assets:/{s}.azurelevel" for s in
                                    ("boot", "asset-load", "entry", "transition", "room")]
            and walkthrough["poses"] == [172, 174, 176, 332, 310, 47, 46, 279]
            and walkthrough["liftFrames"] == walkthrough["drink"][1] - walkthrough["drink"][0] + 1 > 0,
            "Missing seated sequence")
    actions = {"settings-format", "mix-master-up", "mix-bgm-up", "mix-system-se-down", "mix-voice-up",
               "mix-ambient-bgm-down", "mix-ambient-se-up", "mix-timer-se-down", "mix-voice-toggle",
               "mix-timer-se-toggle", "music-quiet"}
    require(actions <= set(initial["clicks"]) and initial["clicks"].count("mix-master-toggle") == 2,
            "Missing clock or mixer input")
    for trial, size in ((initial, 8), (reopen, 3)):
        require(trial["sources"] == sum(data["channels"]) and trial["mixQueries"] == len(trial["probes"]) == size,
                "Incomplete mix queries")
    samples = {p["probe"]: p for p in initial["probes"]}
    changed = [1, 0, [55, 50, 45, 55, 45, 55, 45], [False, False, False, True, False, False, True]]
    final = [1, 0, [55, 45, 45, 55, 45, 55, 45], changed[3]]
    require(samples["clock"]["settings"] == [1, 1, [50, 45, 50, 50, 50, 50, 50], [False] * 7]
            and samples["changed"]["settings"] == samples["restore"]["settings"] == changed
            and samples["silence"]["settings"] == [1, 0, changed[2], [True, *changed[3][1:]]]
            and all(samples[s]["settings"] == final for s in ("linked", "playlist", "room"))
            and all(p["settings"] == final for p in reopen["probes"]), "Lost linked settings")
    a, b, c = (samples[k]["position"] for k in ("changed", "silence", "restore"))
    require(any(a[key] < b[key] < c[key] for key in a.keys() & b.keys() & c.keys()), "Muted cursor did not advance")
    for name in FIELDS:
        scope = ("12/24 hour clock and cold reopen" if name == "TimeFormat" else
                 "Gain, mute state and cold reopen across the native room mix")
        preferences[name]["evidence"].append(dict(level="player-partial", record=DESKTOP, scope=scope,
                                                   task=initial["task"], reopenTask=reopen["task"]))

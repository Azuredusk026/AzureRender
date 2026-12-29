"""Join locked Recovery feature catalogs without treating source rows as runtime coverage."""

import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import re


def record(entry, preconditions, inputs, expected, persistence, source, engine_gap, evidence=None):
    return {"entry": entry, "preconditions": preconditions, "input": inputs, "expected": expected,
            "persistence": persistence, "source": source, "engineGap": engine_gap,
            "evidence": evidence or []}


def enum_values(text):
    result = {}
    declared = {}
    for name, value in re.findall(r"^\s*(\w+)\s*=\s*(\w+)\s*,?\s*$", text, re.MULTILINE):
        number = int(value) if value.isdecimal() else declared[value]
        if name in declared:
            raise ValueError(f"Duplicate enum name: {name}")
        declared[name] = number
        result.setdefault(number, name)
    if not result:
        raise ValueError("Missing enum values")
    return result


def story_rows(inventory, routes, scenario_types):
    groups = {group["ID"]: group for group in inventory["groups"]}
    by_group = inventory["commandsByGroup"]
    if len(groups) != len(inventory["groups"]) or by_group.keys() != groups.keys():
        raise ValueError("Story groups and command index differ")
    commands = inventory["commands"]
    partition = Counter()
    for group, positions in list(by_group.items()) + list(inventory["commandsWithoutGroup"].items()):
        for row in positions:
            if not 0 <= row < len(commands) or commands[row]["ScenarioGroupID"] != group:
                raise ValueError(f"Incorrect command row {row} in {group}")
            partition[row] += 1
    if partition != Counter(range(len(commands))):
        raise ValueError("Each command row must occur in the index exactly once")
    branches = defaultdict(list)
    for branch in routes["branches"]:
        group = branch["group"]
        positions = by_group.get(group, ())
        if branch["row"] not in positions or any(x["row"] not in positions for x in branch["targets"]):
            raise ValueError(f"Branch outside its source group: {branch}")
        branches[group].append(branch)

    opening = {"tutorial_01", "main_01"}
    evidence = {item: "opening-story.md" for item in opening}
    for episode in range(2, 6):
        evidence[f"main_{episode:02}"] = "opening-story.md#主线第二至第五章"
    for episode in range(6, 13):
        evidence[f"main_{episode:02}"] = "opening-story.md#主线第六至第十二章"
    evidence["pomodoroend_11"] = "work-conversation.md"
    result = {}
    for item, group in groups.items():
        category = scenario_types[int(group["Scenario"])]
        preliminary = {name: group[name] for name in ("UnlockLevel", "UnlockStoryEpisode", "ContentType", "PlayTiming")}
        preliminary["arguments"] = [group[key] for key in ("Arg1", "Arg2", "Arg3")]
        if category == "Tutorial":
            entry, persistence = "Startup tutorial and story log", "Tutorial completion and story log progress"
        elif category in {"MainScenario", "AfterScenario", "DLCScenario"}:
            entry, persistence = "ScenarioGroupMasterWrapper.PlayableScenario", "Check chapter progress and story log"
        else:
            entry, persistence = category, "Check any progress and temporary state for this trigger"
        result[item] = record(
            entry, preliminary, "Trigger the group and exercise each applicable choice",
            "Execute source commands in order with in-group branching",
            persistence, {"group": item, "category": category, "episode": group["EpisodeNumber"],
                          "commandRows": by_group[item], "branches": branches[item]},
            "Check chapter actions, body and face, camera, layout and window effects" if item in opening else
            "Confirm actual trigger, reachable branches and full room execution",
            [{"level": "player-partial", "record": evidence[item]}] if item in evidence else None)
    if "main_32" in result:
        result["main_32"]["evidence"].append({
            "level": "player-partial", "record": "story-routes.md#主线第三十二章的循环选择",
            "scope": "Read-only loop dialogue route, rows 985-998"})
    return result, sorted(row for positions in inventory["commandsWithoutGroup"].values() for row in positions)


CHAPTER_RUN = "evidence/2026-12-23/chapter-entries.json"


def attach_chapter_entries(story, raw, inventory_digest):
    """Credit only the observed openings. A skip save is not a full reading."""
    digest = hashlib.sha256(raw.replace(b"\r\n", b"\n")).hexdigest()
    if digest != "5040e5adfbc76e1a5ab3ce30d5aaafac022521ada7ffc7885745631020e2770e":
        raise ValueError("Chapter replay does not match the reviewed receipt")
    receipt = json.loads(raw)
    expected = [f"main_{number:02}" for number in range(13, 34)] + ["later_01", "later_02", "later_03"]
    batches = {batch["task"]: batch for batch in receipt["batches"]}
    if (receipt["sourceInventorySHA256"] != inventory_digest or
            [row["group"] for row in receipt["observed"]] != expected or
            batches[11765]["saveAfter"] != batches[11774]["saveBefore"] or
            batches[11774]["saveAfter"] != batches[11774]["saveBefore"]):
        raise ValueError("Chapter replay source or read history differs")
    additions = []
    for line in receipt["observed"]:
        entry = story.get(line["group"])
        rows = [voice["row"] for voice in line["voices"]]
        if (entry is None or entry["source"]["category"] != "MainScenario" or
                entry["source"]["episode"] != str(line["episode"]) or
                not rows or not set(rows) <= set(entry["source"]["commandRows"])):
            raise ValueError(f"Chapter replay source row mismatch: {line['group']}")
        scope = "Normal entry, original opening voice and skip save"
        if line["episode"] == 32:
            scope = "Normal entry, two loop voices, selection 990, voiced replies and skip save"
        elif line["episode"] >= 33:
            scope += ", reopened from the story log without rewriting progress"
        additions.append((entry, {"record": CHAPTER_RUN, "sha256": digest, "level": "player-partial",
                                  "task": line["task"], "voiceRows": rows, "scope": scope}))
    for entry, evidence in additions:
        if evidence not in entry["evidence"]:
            entry["evidence"].append(evidence)


EXTRA_RUN = "evidence/2026-12-23/extra-stories.json"
EXTRA_HASH = "6d9a9ce510e80362901b6e058845000ce7e174cf0be0c24c693715ed37647019"
CONVERSATION_RUN = "evidence/2026-12-23/conversation.json"
CONVERSATION_HASH = "eafe4b811f26fdee0ee9088c0b4c840f9cd99f9b11d4cb3c9fd16807042c2325"


def checked_readings(story, raw, inventory_digest, commands, pin, category):
    """Match whole ordered voice lists and all source commands before assigning any credit."""
    digest = hashlib.sha256(raw.replace(b"\r\n", b"\n")).hexdigest()
    if digest != pin:
        raise ValueError("Room readings do not match the reviewed receipt")
    receipt = json.loads(raw)
    if receipt["sourceInventorySHA256"] != inventory_digest:
        raise ValueError("Room readings use a different source inventory")
    entries = {}
    for line in receipt["observed"]:
        group = line["group"]
        item = story.get(group)
        actual = [v["row"] for v in line["voices"]]
        if (group in entries or not item or item["source"]["category"] != category or
                item["source"]["commandRows"] != line["commandRows"] or not actual or
                any(commands[i]["ScenarioGroupID"] != group for i in line["commandRows"]) or
                actual != [i for i in line["commandRows"] if int(commands[i]["Command"]) == 0]):
            raise ValueError(f"Room readings differ from the source sequence: {group}")
        entries[group] = item, line, actual
    return receipt, entries


def attach_extra_readings(story, raw, inventory_digest, commands):
    receipt, entries = checked_readings(story, raw, inventory_digest, commands, EXTRA_HASH, "ExtraScenario")
    runs = receipt["runs"]
    if (list(entries) != ["extra_01", "extra_02", "extra_03"] or len(runs) != 5 or
            len({run["ledgerSHA256"] for run in runs}) != 1 or
            any(prev["saveAfter"] != current["saveBefore"] for prev, current in zip(runs, runs[1:])) or
            runs[0]["saveBefore"] != runs[0]["saveAfter"] or runs[-1]["saveBefore"] != runs[-1]["saveAfter"] or
            runs[-1]["replayRows"] != [rows[0] for _, _, rows in entries.values()]):
        raise ValueError("Unexpected extra story history or replay order")
    for run, (item, line, rows) in zip(runs[1:-1], entries.values(), strict=True):
        gate = item["preconditions"]
        if (gate["ContentType"] != "PurchaseEnvironment" or gate["arguments"][0] != line["purchase"] or
                run["task"] != line["task"] or run["saveBefore"] == run["saveAfter"]):
            raise ValueError("Unexpected extra story purchase or progress")
    for item, line, rows in entries.values():
        evidence = {"record": EXTRA_RUN, "sha256": EXTRA_HASH, "level": "player-partial",
                    "task": line["task"], "voiceRows": rows, "replay": runs[-1]["task"],
                    "scope": "Confirmed purchase, all original voices in order, completion and log opening"}
        if evidence not in item["evidence"]:
            item["evidence"].append(evidence)


def attach_conversation_readings(story, raw, inventory_digest, commands):
    receipt, entries = checked_readings(story, raw, inventory_digest, commands, CONVERSATION_HASH, "SmallTalk")
    rules = {"smalltalk_03": ("main_09", "SmallTalk_CatHeadphone", "GameStartAndBreak", "GameStart"),
             "smalltalk_02": ("main_16", "None", "Break", "Break")}
    first, reopened = receipt["runs"]
    if (list(entries) != list(rules) or first["clicks"] != ["room-voice-talk"] or
            first["saveBefore"] == first["saveAfter"] or
            first["saveAfter"] != reopened["saveBefore"] or reopened["saveBefore"] != reopened["saveAfter"] or
            first["achievements"] != reopened["achievements"] or first["times"][:1] != reopened["times"] or
            len(first["times"]) != 2 or len(set(reopened["audioStarts"])) != 1):
        raise ValueError("Unexpected conversation progress or same-day replay")
    for group, (item, line, _) in entries.items():
        gate = item["preconditions"]
        if (line["task"] != first["task"] or
                (gate["UnlockStoryEpisode"], gate["ContentType"], gate["PlayTiming"], line["trigger"]) != rules[group]):
            raise ValueError("Unexpected conversation trigger: " + group)
    for item, line, rows in entries.values():
        evidence = {"record": CONVERSATION_RUN, "sha256": CONVERSATION_HASH, "level": "player-partial",
                    "task": line["task"], "voiceRows": rows, "reopen": reopened["task"],
                    "scope": line["trigger"] + ", original voices, read progress, award and same-day reopen"}
        if evidence not in item["evidence"]:
            item["evidence"].append(evidence)


def attach_click_replay(story, receipt, inventory_hash, record_name, scope="Timer phase talk and original audio"):
    if receipt["sourceInventorySHA256"] != inventory_hash:
        raise ValueError("Player replay uses a different story inventory")
    evidence = {"level": "player-partial", "record": record_name, "scope": scope}
    for run in receipt["observed"]:
        for line in run["groups"]:
            item = story.get(line["group"])
            if item is None or line["row"] not in item["source"]["commandRows"]:
                raise ValueError(f"Player replay group and source row differ: {line}")
            if evidence not in item["evidence"]:
                item["evidence"].append(evidence)


def attach_choice_replay(story, receipt, inventory_hash, record_name):
    if receipt["sourceInventorySHA256"] != inventory_hash:
        raise ValueError("Choice replay uses a different story inventory")
    for run in receipt["observed"]:
        item = story[run["group"]]
        positions = item["source"]["commandRows"]
        next_row = dict(zip(positions, positions[1:]))
        choices = sorted(item["source"]["branches"], key=lambda branch: branch["row"])
        if run["row"] != positions[0] or len(choices) != len(run["branches"]):
            raise ValueError(f"Choice replay has a different opening or branch count: {run['group']}")
        for index, (observed, choice) in enumerate(zip(run["branches"], choices), 1):
            response = observed["responseRow"]
            if (observed["option"] != index or response not in [target["row"] for target in choice["targets"]]
                    or next_row.get(response) != observed["endRow"]):
                raise ValueError(f"Choice replay differs from the original branch: {observed}")
        item["evidence"].append({"level": "player-partial", "record": record_name,
                                 "scope": "Break input, choice prompt, resumed replies and completion"})


def window_rows(scene, types):
    cases = scene["cases"]
    if set(cases) != {str(number) for number in types}:
        raise ValueError("Scene branches and window enum differ")
    result = {}
    for number, name in sorted(types.items()):
        branch = cases[str(number)]
        if branch["name"] != name:
            raise ValueError(f"Scene branch name disagrees with window enum: {number}")
        proof = {"Day": "windows-atmosphere.md", "Sunset": "windows-atmosphere.md",
                 "City": "city-window.md", "Cloudy": "cloudy-lighting.md"}.get(name)
        result[name] = record(
            "WindowViewService.ActivateWindow", {"scene": "RoomScene"}, name,
            "Enable the matching scene branch; verify scene output and branch interactions",
            "Check user selection in EnviromentData separately from isolated activation",
            {"windowViewType": number, "gameObject": branch["gameObject"]},
            "Check runtime switching and paired original frames",
            [{"level": "player-partial", "record": proof}] if proof else None)
    return result


def attach_window_references(windows, images):
    cases = images["isolated"]["cases"]
    if set(cases) != {str(row["source"]["windowViewType"]) for row in windows.values()}:
        raise ValueError("Isolated reference does not cover the scene branches")
    for name, row in windows.items():
        case = cases[str(row["source"]["windowViewType"])]
        if case["case"] != name:
            raise ValueError(f"Window reference image name disagrees with scene: {name}")
        row["evidence"].insert(0, {"level": "source-isolated", "record": "window-references.md",
                                   "sha256": case["sha256"]})


WINDOW_RUN = "evidence/2026-12-05/room-all-windows-l2.json"


def attach_window_run(windows, raw, scene_digest):
    """Bind the archived batch to the exact set of scene branches it exercised."""
    digest = hashlib.sha256(raw.replace(b"\r\n", b"\n")).hexdigest()
    if scene_digest != "0b3f980b6c9a4d200eea6788c11e8e4d4c734b5c32154e4f7d64ccbf45a38aaa" or \
            digest != "7e3f3a3fcae12fc41f1ee57f99c32a80fe62b4bdb859fbe3e525f82e0e6549d1":
        raise ValueError("Window run and source scene must match the archived evidence")
    receipt = json.loads(raw)
    count = receipt["caseCount"]
    numbered = [(row["source"]["windowViewType"], name) for name, row in windows.items()]
    if (not all(type(i) is int for i, _ in numbered) or len(numbered) != count or
            {i for i, _ in numbered} != set(range(count)) or
            receipt["nativeDrawnCases"] != count or receipt["screenCaptures"] != count):
        raise ValueError("Incomplete set of window selections, draws or screenshots")
    selections = "\n".join(f"{i} {name}" for i, name in sorted(numbered))
    if hashlib.sha256(selections.encode()).hexdigest() != "78a656b7c269ee992c7950b642163751a4c0a7ff3f1c2e5e68daece6a4c3a8d2":
        raise ValueError("Unexpected window identities")
    for number, name in numbered:
        windows[name]["evidence"].append({
            "level": "player-partial", "record": WINDOW_RUN, "basis": "batch",
            "selection": f"reference-window-{number}", "sha256": digest, "run": receipt["run"],
            "scope": "Native draw and screen capture in the archived all-window run",
        })


def unlock_rows(catalog, story, windows):
    result = {}
    for kind in ("environment", "decoration"):
        rows = {}
        for name, rule in catalog[kind].items():
            source = {"unlockItem": name, "windowCase": name if kind == "environment" and name in windows else None}
            policy = rule["policy"]
            if policy == "scenario" and rule["scenario"] not in story:
                raise ValueError(f"Unlock {name} has unknown story group: {rule['scenario']}")
            if policy == "purchase":
                entry, inputs, persistence = ("UnlockConditionService.Purchase", "Confirm purchase at source cost",
                                              "PointPurchaseData and point balance")
            elif policy in {"scenario", "always"}:
                entry, inputs = "UnlockConditionService.IsUnlocked", "Open selector and inspect availability"
                persistence = "Read PlayedScenarioGroupIDs" if policy == "scenario" else "None for eligibility"
            else:
                raise ValueError(f"Unknown unlock policy: {policy}")
            rows[name] = record(entry, rule, inputs, "Apply source rule and show matching item on selection",
                                persistence, source, "Check selection, appearance and reopening in the full room",
                                [{"level": "player-partial", "record": "ambient-access.md"}]
                                if kind == "environment" and name in {"HeavyRain", "LightRain", "City"} else None)
        result[kind] = rows
    return result


ENVIRONMENT_RUN = "evidence/2026-12-23/environment.json"


def attach_environment_run(items, windows, sounds, raw, identities, hashes):
    """Credit menu selection and persistence separately from playing prerequisite stories."""
    digest = hashlib.sha256(raw.replace(b"\r\n", b"\n")).hexdigest()
    if digest != "d47f00ed6570f40e8c445c54b0e430587c3bad51332f49b2eb31dcb026813de8":
        raise ValueError("Environment replay does not match the reviewed receipt")
    proof = json.loads(raw)
    batches = proof["batches"]
    if (proof["ambientEnumSHA256"] != hashes["AmbientSoundType.cs"] or
            proof["grantSourceSHA256"] != hashes["OneTimePointGrantService.cs"] or
            proof["unlockSHA256"] != identities["unlock-catalog"] or
            proof["windowScenesSHA256"] != identities["window-scenes"] or
            len(batches) != 4 or any(a["after"] != b["before"] for a, b in zip(batches, batches[1:])) or
            batches[-1]["before"] != batches[-1]["after"] or proof["mixWrites"] != 55):
        raise ValueError("Environment replay catalog or profile chain differs")
    views = {row["id"]: row["name"] for row in proof["views"]}
    loops = {row["id"]: row["name"] for row in proof["loops"]}
    if (len(views) != len(proof["views"]) or len(loops) != len(proof["loops"]) or
            views != {row["source"]["windowViewType"]: name for name, row in windows.items()} or
            loops != {k: v for k, v in sounds.items() if v not in {"Fireworks_First", "Fireworks_Second"}} or
            set(views.values()) | set(loops.values()) != items.keys()):
        raise ValueError("Environment source IDs differ")
    charges = {row["name"]: row["cost"] for row in proof["purchases"]}
    expected = {name: row["preconditions"]["cost"] for name, row in items.items()
                if row["preconditions"]["policy"] == "purchase"}
    if (len(charges) != len(proof["purchases"]) or expected != charges or
            any(views.get(row["view"]) != row["name"] for row in proof["purchases"]) or
            proof["initial"]["earned"] + proof["firstGrant"] - sum(charges.values()) != proof["remaining"]):
        raise ValueError("Unexpected environment purchase or credit")
    additions = []
    for name, item in items.items():
        rule = item["preconditions"]
        if rule["policy"] == "scenario" and rule["scenario"] not in proof["readPrerequisites"]:
            raise ValueError(f"Missing preloaded scenario for {name}")
        for key, rows, index, scope in (
                ("loop", proof["loops"], 1, "Loop source, playback start and persisted gain"),
                ("view", proof["views"], 2, "Window selection and saved ID")):
            for row in rows:
                if row["name"] != name:
                    continue
                evidence = {"level": "player-partial", "record": ENVIRONMENT_RUN, "sha256": digest,
                            "task": batches[index]["task"], key: row["id"], "scope": scope}
                if key == "view":
                    if name in charges:
                        evidence["cost"] = charges[name]
                        evidence["purchaseTask"] = batches[0]["task"]
                    additions.append((windows[name], evidence))
                additions.append((item, evidence))
    for row, evidence in additions:
        if evidence not in row["evidence"]:
            row["evidence"].append(evidence)


def settings(text):
    internal_fields = {"AmbientBGMVolumeBeforeStory", "AmbientSEVolumeBeforeStory", "IsAppliedTimerSeMigrationOnStartup"}
    fields = re.findall(r"^\s*public\s+([\w<>]+)\s+(\w+)\s*(?:=[^;\n]*)?;\s*$", text, re.MULTILINE)
    return {name: record(
        "SettingData", {"type": field_type}, "Change applicable Windows preference and reopen",
        "Apply original value range and restore the saved preference",
        "SettingData", {"field": name}, "Verify original settings UI, available choices and persistence",
        [{"level": "player-partial", "record": "room-language.md"}] if name == "GameLanguage" else None)
        for field_type, name in fields if name not in internal_fields}


def platform_rows():
    local = "Check source controls and local failure/recovery in the room"
    live = "Check real service with an authorized disposable profile"
    cases = {
        "windows-display": ("SettingService and ScreenSystem", "Change display and window states",
                            "SettingData", local),
        "local-media": ("FileBrowser and ImageContent", "Open valid and damaged local media; cancel picker",
                        "Media selection and preferences", local),
        "steam-start-dlc": ("SteamManager", "Start Steam and check installed content",
                            "Steam session and content eligibility", live),
        "steam-achievements": ("SteamAchievements", "Read, update and reopen user statistics",
                               "Steam user statistics", live),
        "game-account": ("LoginFlow", "Exercise account, consent, cancellation and maintenance",
                         "Authorized test account and profile", live),
        "game-account-sync": ("SaveDataSync", "Upload and download, then repeat after a connection failure",
                              "Publisher profile and local save stamps", live),
        "steam-cloud": ("Steam client", "Sync the same build and profile on two machines",
                        "Platform cloud and local saves", live),
        "news-media": ("LoginFlow and ImageContent", "Load, cancel and recover news or image requests",
                       "News state and image cache", local),
    }
    return {name: record(entry, {"profile": "isolated"}, inputs, "Match the associated platform acceptance case",
                         persistence, {"record": "platform-scenarios.md"}, gap,
                         [{"level": "player-partial", "record": "platform-scenarios.md#windows-窗口回归"}]
                         if name == "windows-display" else None)
            for name, (entry, inputs, persistence, gap) in cases.items()}


def player_coverage(rows):
    counts = {}
    for kind, items in rows.items():
        observed = sum(any(proof["level"].startswith("player-") for proof in row["evidence"])
                       for row in items.values())
        counts[kind] = {"catalog": len(items), "withPlayerEvidence": observed,
                        "withoutPlayerEvidence": len(items) - observed}
    return counts


def file_hash(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def assemble(source, locks):
    names = ("story-inventory", "story-routes", "window-scenes", "window-references", "unlock-catalog")
    paths = {name: locks / (name + ".json") for name in names}
    identities = {name: file_hash(path) for name, path in paths.items()}
    inventory, routes, scene, images, unlocks = (json.loads(paths[name].read_bytes()) for name in names)
    if any(data["sourceSHA256"]["storyInventory"] != identities["story-inventory"] for data in (routes, unlocks)):
        raise ValueError("Catalogs have different story inventory identities")

    scripts = source / "Assets/Scripts/Assembly-CSharp/Bulbul"
    source_paths = ("MasterData/ScenarioType.cs", "ScenarioGroupMasterWrapper.cs", "WindowViewType.cs",
                    "WindowViewService.cs", "EnvironmentTypeExtensions.cs", "AmbientSoundType.cs",
                    "DecorationService.cs", "GameLanguageType.cs", "SettingData.cs", "SettingService.cs",
                    "AllPlatformSettingData.cs", "WindowModeType.cs", "WindowResolutionType.cs",
                    "UnlockConditionService.cs", "OneTimePointGrantService.cs")
    path_for = {name: scripts / name for name in source_paths}
    path_for["DecorationService.cs"] = scripts.parent / "DecorationService.cs"
    source_hashes = {name: file_hash(path) for name, path in path_for.items()}
    if any(value != source_hashes["WindowViewType.cs"] for value in (scene["sourceEnumSHA256"], images["sourceEnumSHA256"])):
        raise ValueError("Scene and reference catalog have different window enum identities")
    read = lambda name: path_for[name].read_text(encoding="utf-8-sig")
    story, unassigned = story_rows(inventory, routes, enum_values(read("MasterData/ScenarioType.cs")))
    from .room_greeting_catalog import START_LOGIC, audit_arrivals
    if any(file_hash(scripts.parent / name) != digest for name, digest in START_LOGIC.items()):
        raise ValueError("Arrival selector sources differ from the reviewed edition")
    arrivals = audit_arrivals(inventory)
    if unassigned != [gap["row"] for gap in arrivals["missing"]]:
        raise ValueError("Unexpected unassigned story commands")
    for pool in arrivals["pools"]:
        for group in pool["episodes"]:
            row = story[group]
            row["entry"] = "RoomGameManager.Awake / HeroineStateGameStartDirection"
            row["preconditions"]["arrivalScenario"] = pool["scenario"]
            row["persistence"] = "Last visit, distinct login days and remaining episodes in this draw"
    for group, reason in arrivals["excluded"].items():
        story[group]["preconditions"]["excludedFromOrdinaryArrival"] = reason
    acceptance = Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room"
    attach_chapter_entries(story, (acceptance / CHAPTER_RUN).read_bytes(), identities["story-inventory"])
    attach_extra_readings(story, (acceptance / EXTRA_RUN).read_bytes(), identities["story-inventory"],
                          inventory["commands"])
    attach_conversation_readings(story, (acceptance / CONVERSATION_RUN).read_bytes(), identities["story-inventory"],
                                 inventory["commands"])
    for batch in ("working-click", "break-click", "break-motion"):
        record_name = f"evidence/2026-11-25/{batch}/verification.json"
        receipt = json.loads((acceptance / record_name).read_bytes())
        attach_click_replay(story, receipt, identities["story-inventory"], record_name)
    idle_record = "evidence/2026-11-25/idle-face/verification.json"
    attach_click_replay(story, json.loads((acceptance / idle_record).read_bytes()), identities["story-inventory"],
                        idle_record, "Normal idle response, original voice, facial weights and mouth release")
    for replay, scope in (("natural", "Spontaneous speech in the ordinary room"),
                          ("calendar", "Original time and worked-time episodes with controlled clock inputs"),
                          ("motions", "Original action cue, synchronized actor parts and native voice"),
                          ("remaining", "Remaining regular source rows and native voices under controlled draws")):
        record_name = f"evidence/2026-11-25/self-talk/{replay}.json"
        receipt = json.loads((acceptance / record_name).read_bytes())
        attach_click_replay(story, receipt, identities["story-inventory"], record_name, scope)
    archive = "evidence/2026-11-25/archived-voice-replays/verification.json"
    attach_click_replay(story, json.loads((acceptance / archive).read_bytes()), identities["story-inventory"],
                        archive, "Recorded timer actions or idle interaction and matching original voice")
    timer_rounds = "evidence/2026-11-26/timer-voice-rounds/verification.json"
    attach_click_replay(story, json.loads((acceptance / timer_rounds).read_bytes()), identities["story-inventory"],
                        timer_rounds, "Timer start and finish controls over complete voice rounds in each mode")
    for batch in ("break-choices", "work-talk-achievement", "second-work-choice"):
        choices_record = f"evidence/2026-11-25/{batch}/verification.json"
        attach_choice_replay(story, json.loads((acceptance / choices_record).read_bytes()),
                             identities["story-inventory"], choices_record)
    for batch, scope in (
        ("birthday-story", "Birthday entry, seven ordered voices, body clips and one-time completion"),
        ("smalltalk-heatstroke", "Main chapter gate, six voiced rows, body clips, achievement and repeat lottery"),
        ("smalltalk-seven", "Cat-headphone story prerequisite, six voiced rows, hand press and seen replay"),
        ("smalltalk-cicada", "Thirteenth chapter gate, six lines, award and restored cicada ambience"),
        ("smalltalk-penguin", "Tenth chapter gate, timed motion, six voiced rows, completion and repeat lottery"),
    ):
        record_name = f"evidence/2026-11-25/{batch}/verification.json"
        proof = json.loads((acceptance / record_name).read_bytes())
        item = story[proof["group"]]
        source_rows = item["source"]["commandRows"]
        voiced = [index for index in source_rows if inventory["commands"][index]["Command"] == "0"]
        if (proof["sourceInventorySHA256"] != identities["story-inventory"] or proof["rows"] != source_rows
                or proof.get("audioRows", proof["rows"]) != voiced or len(proof["audioSHA256"]) != len(voiced)):
            raise ValueError(f"Spoken story replay and source inventory differ: {proof['group']}")
        item["evidence"].append({"level": "player-partial", "record": record_name, "scope": scope})
    windows = window_rows(scene, enum_values(read("WindowViewType.cs")))
    attach_window_references(windows, images)
    attach_window_run(windows, (acceptance / WINDOW_RUN).read_bytes(), identities["window-scenes"])
    items = unlock_rows(unlocks, story, windows)
    book_record = "evidence/2026-11-25/book-decoration/verification.json"
    book_proof = json.loads((acceptance / book_record).read_bytes())
    if book_proof["unlocksSHA256"] != identities["unlock-catalog"]:
        raise ValueError("Book arrangements use a different unlock catalog")
    for name in book_proof["sourceGroups"]:
        item = items["decoration"][name]
        if item["preconditions"].get("scenario") != book_proof["prerequisite"]:
            raise ValueError(f"Book menu prerequisite differs from source: {name}")
        item["evidence"].append({"level": "player-partial", "record": book_record,
                                 "scope": "Room menu selection, saved layout ID and distinct rendered arrangement"})
    from .room_replay_coverage import CALLS, COLLECTION, attach_calls, attach_collection, receipt as replay
    attach_collection(items["decoration"], replay(acceptance, COLLECTION), identities["unlock-catalog"])
    attach_calls(story, replay(acceptance, CALLS), identities["story-inventory"], arrivals["pools"], inventory["commands"])
    sound_types = enum_values(read("AmbientSoundType.cs"))
    sounds = set(sound_types.values())
    for name, row in items["environment"].items():
        sound = "Fireworks_First" if name == "Fireworks" else name
        row["source"]["ambientSound"] = sound if sound in sounds else None
        if not (row["source"]["ambientSound"] or row["source"]["windowCase"]):
            raise ValueError(f"Environment has no source audio or window branch: {name}")
    attach_environment_run(items["environment"], windows, sound_types, (acceptance / ENVIRONMENT_RUN).read_bytes(),
                           identities, source_hashes)
    languages = {name: record("GameLanguageType", {"languageID": number}, "Switch language and reopen",
                              "Refresh visible source text while retaining current voice",
                              "SettingData.GameLanguage", {"languageID": number},
                              "Check remaining interfaces and operating system language selection",
                              [{"level": "player-partial", "record": "room-language.md"}])
                 for number, name in enum_values(read("GameLanguageType.cs")).items() if number != 0}
    preferences = settings(read("SettingData.cs"))
    from .room_replay_coverage import DESKTOP, TIMER_SOUNDS, attach_desktop, attach_timer_sounds
    attach_desktop(preferences, replay(acceptance, DESKTOP), source_hashes["SettingData.cs"])
    attach_timer_sounds(preferences, replay(acceptance, TIMER_SOUNDS), source_hashes["SettingData.cs"])
    for name, enum in (("WindowMode", "WindowModeType.cs"), ("WindowResolution", "WindowResolutionType.cs")):
        preferences[name]["source"]["values"] = enum_values(read(enum))
    if "FirstDayInWeek" not in read("AllPlatformSettingData.cs") or "ChangeFirstday" not in read("SettingService.cs"):
        raise ValueError("Missing first day of week settings source")
    preferences["FirstDayInWeek"] = record(
        "SettingService.ChangeFirstday", {"type": "DayOfWeek"}, "Set start of week and reopen the calendar",
        "Group and display the week starting on the selected day", "AllPlatformSettingData.FirstDayInWeek",
        {"field": "FirstDayInWeek"}, "Check first day of week in the statistics and calendar UI")
    rows = {"story": story, "window": windows, **items, "language": languages,
            "setting": preferences, "platform": platform_rows()}
    known_entries = [
        ("story", ("tutorial_01", "main_01"), "evidence/2026-11-26/room-story-interface/verification.json",
         "Original dialogue and choice controls in the room, manual advance and cold chapter entry"),
        ("story", ("smalltalk_05",), "evidence/2026-11-26/penguin-room-layers/verification.json",
         "Layered body, eyes and mouth sampled from six in-room voices, interruption and cold restart"),
        ("environment", ("Chicada",), "room-voice.md#第四组日常闲谈", "Story completion, manual ambience and cold restart"),
        ("window", ("FerrisWheel",), "window-references.md#摩天轮", "Animated wheel, switching and cold reopen"),
        ("environment", ("FerrisWheel",), "window-references.md#摩天轮", "Points purchase and persistence"),
        ("window", ("ValentineSweets",), "window-references.md#情人节甜点", "Original mesh emitters, selection and cold restart"),
        ("environment", ("ValentineSweets",), "window-references.md#情人节甜点", "Scenario eligibility and expiry in the room menu"),
        ("environment", ("WindBell", "Fireworks", "TurtleDove", "LightRain", "Frog1", "Whale"),
         "opening-story.md#主线第六至第十二章", "Story audio cues during main chapters"),
        ("decoration", ("Book_1", "Book_5"), "opening-book-layout.md", "Opening layout and profile restoration"),
        ("platform", ("local-media",), "platform-scenarios.md#player-本地媒体入口", "Local media Player project"),
        ("setting", ("IsPlaySelfTalk",), "room-voice.md#休息独白", "Filter, cold restart and protected format"),
        ("setting", ("FirstDayInWeek",), "work-progression.md#日历每周起始日", "Calendar week layout"),
        ("setting", ("TimerSoundSettingData", "TimerSEVolumeInfo"), "room-probe.md#计时音效偏好", "Timer sound panel"),
        ("setting", ("GraphicQuality", "RenderScale"), "room-parity-audit.md#分档读回",
         "Isolated C49 Player reads actual MSAA, cascade atlas and scene dimensions for a saved profile"),
        ("setting", ("ActiveFramerate", "DeactiveFramerate"), "platform-scenarios.md#windows-前后台帧率",
         "Foreground and background caps in separate Player launches, persistence and command line override"),
        ("setting", ("IsUseVerticalSync",), "platform-scenarios.md#windows-垂直同步",
         "Player swapchain presentation and preference restoration"),
        ("setting", ("WindowMode", "WindowResolution", "IsAlwaysOnTop"),
         "platform-scenarios.md#windows-启动显示设置", "Window startup settings"),
    ]
    for kind, keys, record_name, scope in known_entries:
        for key in keys:
            rows[kind][key]["evidence"].append({"level": "player-partial", "record": record_name, "scope": scope})
    return {"schemaVersion": 1, "reference": "Recovery Windows 1.17.3", "catalogSHA256": identities,
            "sourceRoot": "Assets/Scripts/Assembly-CSharp", "sourceSHA256": {
                ("Bulbul/" if path.parent != scripts.parent else "") + name: source_hashes[name]
                for name, path in path_for.items()} | START_LOGIC,
            "arrivals": arrivals,
            "rows": rows, "unassignedStoryCommandRows": unassigned, "playerCoverage": player_coverage(rows),
            "summary": {**{kind: len(values) for kind, values in rows.items()},
                        "storyCategories": len({row["source"]["category"] for row in story.values()}),
                        "storyCommands": len(inventory["commands"]), "branchTargets": routes["summary"]["targets"],
                        "environmentsWithWindow": sum(bool(row["source"]["windowCase"])
                                                      for row in items["environment"].values()),
                        "environmentsWithAudio": sum(bool(row["source"]["ambientSound"])
                                                     for row in items["environment"].values())}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("source", "locks", "output"):
        parser.add_argument("--" + argument, type=Path, required=True)
    args = parser.parse_args()
    document = assemble(args.source, args.locks)
    with args.output.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(document, stream, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
        stream.write("\n")
    print(json.dumps({"summary": document["summary"], "sha256": file_hash(args.output)}))

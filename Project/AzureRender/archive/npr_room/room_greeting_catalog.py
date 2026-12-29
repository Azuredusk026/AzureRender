"""Resolve ordinary Room starts by the source's (scenario, episode) pairs."""

# Save data uses this sequence. Numeric suffixes are not episode numbers.
POOLS = ((17, 1), (12, 12), (13, 17), (14, 8), (15, 2), (16, 1), (1400, 9), (1402, 4), (1404, 5), (1406, 7))
START_LOGIC = {
    "GamePlayingDefectDirection.cs": "118704dd4d6146f48cbbbad0af746e8a6a9f6337bb787cab196755909be894aa",
    "Bulbul/RoomGameManager.cs": "d4e7f90ebff414671269a8933d3b7fcb1b4f38390871bdadbcf8e6e20a50bf2c",
    "Bulbul/PlayerData.cs": "c4f6dab4cb76e8ca6e2504e1541b0af4ca185615106039078134fe3392075bb8",
    "GameStartTalkSelector.cs": "fb08f4d992d4064847a27f87a27cd616083df4cfb8403fa2eb4cb53a1a9b7be2",
    "HeroineStateGameStartDirection.cs": "32a16fb8007a8d05730da9cb26782ab3dde20ca9fcc65f6311075f3e36012674",
    "Bulbul/StartDirectionData.cs": "30bd640d5a86df23a35160304ce25266edade02f781e49607cd91a1b66132a3b",
    "Bulbul/TimeOfDayProvider.cs": "255a256b2e622d35178f221f374299cfaba807fb1edbe6a0469392d251edcd45",
    "Bulbul/ProbabilityUtility.cs": "33deb84a7eb6a1fc80fd7bbaa88acfa5b915d7d1f4063d8fd1e758c170ad36b5",
    "RandomList.cs": "b33aa6486ce760859181d875b17c688f344df3b6838524877f95bf8fa4f49d1a",
}


def select_groups(story):
    """Require one nonempty record per reachable episode, in source draw order."""
    selected, limits = {}, dict(POOLS)
    for group in story["groups"]:
        kind = int(group["Scenario"])
        if kind not in limits:
            continue
        key = kind, int(group["EpisodeNumber"])
        if key in selected:
            raise ValueError("Duplicate arrival episode")
        selected[key] = group["ID"]
    pools, used = [], set()
    for kind, count in POOLS:
        names = []
        for episode in range(1, count + 1):
            name = selected.get((kind, episode))
            if not name or name in used or not story["commandsByGroup"].get(name):
                raise ValueError("Missing arrival episode")
            names.append(name)
            used.add(name)
        pools.append(names)
    return pools


def audit_arrivals(story):
    pools = select_groups(story)
    localized = {row["ID"] for row in story["localization"]}
    gaps = []
    for index, slot, prefix in ((1902, 1, "game_start_02_CameraTouch_"), (1941, 2, "game_start_02_")):
        missing = prefix + "010"
        command = story["commands"][index]
        actual = pools[slot][9]
        if (story["commandsWithoutGroup"].get(missing) != [index] or command["ScenarioGroupID"] != missing
                or command["LocalizationID"] != "game_start_02_010" or command["LocalizationID"] in localized
                or missing in story["commandsByGroup"] or actual != prefix + "011"
                or story["commandsByGroup"][actual] != [index + 1]):
            raise ValueError("Arrival episode 10 or source gap changed")
        gaps.append(dict(row=index, group=missing, localization=command["LocalizationID"],
                         hasGroup=False, hasLocalization=False, episode10Group=actual, episode10Row=index + 1))
    excluded = {"game_start_01_001": "tutorial-entry", "game_start_03_CameraTouch_009": "empty-outside-pool",
                "game_start_10_CameraTouch_001": "photography-debug"}
    candidates = {v["ID"] for v in story["groups"] if v["ID"].startswith("game_start_")}
    reachable = {group for pool in pools for group in pool}
    if candidates != reachable | excluded.keys() or story["commandsByGroup"]["game_start_03_CameraTouch_009"]:
        raise ValueError("Unexpected arrival group coverage")
    rows = [i for name in reachable for i in story["commandsByGroup"][name]]
    if sorted(rows) != [i for i in range(1893, 1963) if i not in (1902, 1941)]:
        raise ValueError("Unexpected arrival command coverage")
    return dict(pools=[dict(scenario=kind, episodes=p) for (kind, _), p in zip(POOLS, pools, strict=True)],
                excluded=excluded, commandCount=len(rows), missing=gaps)

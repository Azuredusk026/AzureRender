"""Record the original final-chapter camera and body transition identities."""

import json
import re

from tools.npr_room.reference_inventory import digest


SOURCE_FILES = (
    "Assets/Scripts/Assembly-CSharp/GameStartCameraDirection.cs",
    "Assets/Scripts/Assembly-CSharp/Bulbul/ScenarioReader.cs",
    "Assets/Scripts/Assembly-CSharp/Bulbul/HeroineService.cs",
)


def source_evidence(source, index, motions, chapter):
    source = source.resolve(strict=True)
    controller = json.loads(index.read_bytes())
    gesture_source = (source / controller["source"]).resolve(strict=True)
    assert gesture_source.is_relative_to(source) and digest(gesture_source) == controller["sourceSHA256"]
    fingerprints = {}
    texts = []
    for relative in SOURCE_FILES:
        path = (source / relative).resolve(strict=True)
        assert path.is_relative_to(source)
        fingerprints[relative] = digest(path)
        texts.append(path.read_text(encoding="utf-8-sig"))
    camera_program, reader, heroine = texts
    assert "_heroineService.ChangeHeroineAnimationImmediately(400);" in camera_program
    assert "_directionService.GameStartCameraDirection.Play();" in reader
    timing = re.search(r"async UniTask ChangeMotion\(\)\s*\{(?P<logic>.*?)\r?\n\t\t\t\}", reader, re.S)["logic"]
    assert "Arg1" in timing and "Arg2" in timing and "WaitWithTimeout" in timing and "30f" in timing
    assert re.search(r"GameStart_Start\s*=\s*400", heroine) and re.search(r"GameStart_End\s*=\s*401", heroine)
    commands = {row["row"]: row for row in chapter["commands"]}
    assert commands[1025]["command"] == "DirectionGameStartCamera"
    assert commands[1029]["command"] == "ChangeMotion" and commands[1029]["bodyMotion"] == 401
    assert commands[1029]["arguments"][:2] == ["0", "1.5"]
    edges = controller["stateTransitions"]
    root, = (item for item in controller["layers"] if item["m_Name"] == "Base Layer")
    machine = controller["machines"][str(root["m_StateMachine"]["fileID"])]
    base = str(machine["m_DefaultState"]["fileID"])
    root_exit = edges["1101623711197532406"]
    assert base == "1102764702798633219" and root_exit["m_IsExit"] == 1
    assert root_exit["m_CanTransitionToSelf"] == 1 and root_exit["m_HasExitTime"] == 0
    assert root_exit["m_HasFixedDuration"] == 1 and root_exit["m_TransitionDuration"] == .05
    assert root_exit["m_Conditions"] == [dict(m_ConditionEvent="MotionType", m_ConditionMode=7, m_EventTreshold=0)]
    photo_arrive = edges["1101743905223825669"]
    gate = str(photo_arrive["m_DstState"]["fileID"])
    photo_state = controller["states"][gate]
    assert gate == "1102886857856239465" and photo_state["m_Motion"]["fileID"] == 0
    assert photo_arrive["m_Conditions"] == [dict(m_ConditionEvent="MotionType", m_ConditionMode=7, m_EventTreshold=63)]
    exit_id, = (str(row["fileID"]) for row in photo_state["m_Transitions"])
    exit_rule = edges[exit_id]
    assert str(exit_rule["m_DstState"]["fileID"]) == base
    assert exit_rule["m_Conditions"] == [dict(m_ConditionEvent="Photo", m_ConditionMode=2, m_EventTreshold=0)]
    photo_type, = (row for row in controller["parameters"] if row["m_Name"] == "Photo")
    assert photo_type["m_Type"] == 4 and photo_type["m_DefaultBool"] == 0
    movement = {}
    for name, identity in (
        ("GameStart_Start", "1102720693607362998"),
        ("GameStartDirectionLoop", "1102869360263227456"),
        ("GameStart_End", "1102828762123815805"),
    ):
        motion = controller["states"][identity]
        assert motion["m_Name"] == name
        movement[name] = {"id": identity, "guid": motion["m_Motion"]["guid"]}
    for name, state in movement.items():
        clip = motions[name]
        assert clip["id"] == state["id"] and clip["guid"] == state["guid"]
        state["clipIndex"] = clip["clipIndex"]
    start_edge, end_edge = edges["1101410168063996305"], edges["1101621785091199902"]
    assert str(start_edge["m_DstState"]["fileID"]) == movement["GameStartDirectionLoop"]["id"]
    assert str(end_edge["m_DstState"]["fileID"]) == movement["GameStart_End"]["id"]
    assert start_edge["m_HasExitTime"] == 1 and end_edge["m_HasExitTime"] == 0
    assert end_edge["m_Conditions"] == [dict(m_ConditionEvent="GameStart_End", m_ConditionMode=1, m_EventTreshold=0)]
    movement["sourceTransitions"] = [
        {"id": "1101410168063996305", "exitTime": start_edge["m_ExitTime"],
         "blendSeconds": start_edge["m_TransitionDuration"]},
        {"id": "1101621785091199902", "trigger": "GameStart_End",
         "blendSeconds": end_edge["m_TransitionDuration"]},
    ]
    return {
        "controllerIndexSHA256": digest(index), "originalControllerSHA256": digest(gesture_source),
        "sourceScripts": fingerprints, "tailRows": [commands[1025], commands[1029]],
        "sourceAnimationChain": movement,
        "rootSelfReturn": {"state": base, "startedBy": "MotionType != 0", "fixedBlendSeconds": .05,
                           "startOffsetSeconds": 0, "transition": "1101623711197532406"},
        "photoLogic": {"arrival": "1101743905223825669", "arrivalFrom": "1102494345407022765",
                       "state": gate, "arrivalCondition": "MotionType != 63", "departure": exit_id,
                       "departureCondition": "Photo == false", "departureBlendSeconds": exit_rule["m_TransitionDuration"],
                       "departureTarget": base},
    }

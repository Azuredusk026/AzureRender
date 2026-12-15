"""Check sampling across a sample -> character -> sample -> character route."""
import json
from pathlib import Path
import subprocess


def check_level_sampling(executable, root, samples):
    root.mkdir()
    project = root / "game"
    subprocess.run([executable, "--create-project", project], check=True, capture_output=True)
    entry = project / "project.azureproject"
    config = json.loads(entry.read_bytes())
    config["startupScene"] = "assets:/lobby.azurelevel"
    entry.write_text(json.dumps(config))
    character = {"schemaVersion": 1, "id": "actor", "sceneType": "character",
        "resources": [{"id": "mesh", "asset": "engine:/assets_public/test_model.gltf"}],
        "nodes": [{"id": "hero", "resourceId": "mesh"}]}
    lobby = {"schemaVersion": 1, "id": "lobby", "sceneType": "sample", "resources": [], "nodes": []}
    for scene in (character, lobby):
        (project / "assets" / (scene["id"]+".azurelevel")).write_text(json.dumps(scene))

    actions = []
    for revision, scene in enumerate(("actor", "lobby", "actor"), 1):
        reference = "assets:/"+scene+".azurelevel"
        frame = 6 * revision
        actions.extend([dict(frame=frame, action="load-level", reference=reference),
                        dict(frame=frame+1, action="wait-level", reference=reference,
                             afterRevision=revision, timeoutFrames=180)])
    replay = root / "route.json"
    replay.write_text(json.dumps(dict(schemaVersion=1, actions=actions)))
    report = root / "runtime.json"
    command = [executable, "--project", entry, "--width", "320", "--height", "180",
               "--smoke-frames", "240", "--headless", "--fixed-frame-step",
               "--game-actions", replay, "--gpu-pass-timing", "--gpu-timing-output", root / "timing.json",
               "--set", "render.antiAliasing=4", "--set", "render.msaaSamples="+str(samples),
               "--set", "runtime.maxFrameRate=0", "--runtime-report", report]
    with (root/"player.log").open("wb") as log:
        subprocess.run(command, cwd=root, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=90)
    record = json.loads(report.read_bytes())
    assert record["levelRevision"] == 4 and record["replayedActions"] == 6 and record["scene"] == "actor"
    text = (root/"player.log").read_text(errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in text
    assert all(word not in text for word in ("VUID-", "Validation Error", "SYNC-HAZARD"))
    assert text.count("Multisample AA spatial fallback: Renderer does not provide multisample shading") == 2
    assert text.count("Multisample AA spatial fallback: Scene multisampling requires two or four samples") == (2 if samples == 3 else 0)
    phases = []
    frames = (root / "timing.passes.jsonl").read_text().splitlines()
    for index, line in enumerate(frames, 1):
        item = json.loads(line)
        passes = {p["name"] for p in item["passes"]}
        character_frame = "character-main" in passes
        assert item["frame"] == index and character_frame != ("sample" in passes), item
        resolve = character_frame and samples in (2, 4)
        for name in ("main-multisample-resolve", "character-opaque-resolve"):
            assert (name in passes) == resolve, (index, name, passes)
        if not phases or phases[-1][0] != character_frame:
            phases.append([character_frame, 0])
        phases[-1][1] += 1
    assert len(frames) == 240 and [p[0] for p in phases] == [False, True, False, True], phases
    print("Verified sample transitions", samples, phases, flush=True)

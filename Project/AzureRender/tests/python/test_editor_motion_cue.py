"""Move a project-authored clip cue and verify native Player animation and sound frames."""
import engine_paths
import argparse
import base64
import os
from pathlib import Path
import struct
import subprocess
import time

from editor_test_host import EditorHost
from test_editor_reply_locales import component, write_tone
from test_editor_story_choice import digest, prepare, read, save


def pencil_rig(path):
    sample = engine_paths.ROOT / "assets_public/gameplay/assets/hero.gltf"
    rig = read(sample)
    joint = next(i for i, node in enumerate(rig["nodes"]) if node.get("name") == "AnimatedJoint")
    rig["animations"] = []
    for name, delta in (("PencilLift", (0, .45, 0)), ("PencilTap", (.3, 0, 0))):
        values = struct.pack("<12f", 0, .5, 1, 0, 0, 0, *delta, 0, 0, 0)
        buffer = len(rig["buffers"])
        rig["buffers"].append(dict(byteLength=len(values), uri="data:application/octet-stream;base64," +
                                   base64.b64encode(values).decode("ascii")))
        view = len(rig["bufferViews"])
        rig["bufferViews"].extend([dict(buffer=buffer, byteOffset=0, byteLength=12),
                                   dict(buffer=buffer, byteOffset=12, byteLength=36)])
        accessor = len(rig["accessors"])
        rig["accessors"].extend([dict(bufferView=view, componentType=5126, type="SCALAR", count=3, min=[0], max=[1]),
                                 dict(bufferView=view+1, componentType=5126, type="VEC3", count=3)])
        rig["animations"].append(dict(name=name, samplers=[dict(input=accessor, output=accessor+1)],
                                      channels=[dict(sampler=0, target=dict(node=joint, path="translation"))]))
    save(path, rig)


def prepare_project(output):
    project = prepare(output)
    assets = project.parent / "assets"
    pencil_rig(assets / "pencil.gltf")
    write_tone(assets / "pencil.wav", 523)
    (assets / "events").mkdir()
    (assets / "events/pencil.lua").write_text("""local frames = {lift = 23, tap = 12}
local elapsedFrames, played = 0, false
function update(dt)
    elapsedFrames = elapsedFrames + dt * 60
    local cue = frames[self:get("azure.animator", "state")]
    if cue and not played and elapsedFrames >= cue then
        self:audio_play()
        played = true
    end
end
""", encoding="utf-8")
    save(assets / "pencil.json", dict(schemaVersion=1, initial="lift", transitions=[],
         states=[dict(name="lift", clip=0, loop=False), dict(name="tap", clip=1, loop=False)]))
    for scene in ("menu", "echo"):
        path = assets / (scene + ".azurelevel")
        level = read(path)
        level["resources"].append(dict(id="pencil", asset="assets:/pencil.gltf"))
        if scene == "menu":
            level["nodes"][0]["components"]["azure.script"] = component("azure.script", asset="assets:/choice.lua")
        else:
            actor = level["nodes"][1]
            actor.update(id="pencil", resourceId="pencil")
            actor["components"].update({
                "azure.animator": component("azure.animator", asset="assets:/pencil.json", state="lift"),
                "azure.audio-source": component("azure.audio-source", asset="assets:/pencil.wav", autoplay=False, loop=False),
                "azure.script": component("azure.script", asset="assets:/events/pencil.lua")})
        save(path, level)
    return project


def playback(player, project, folder, cue, clip):
    folder.mkdir()
    events = []
    for frame, key in ((8, 49), (60, 82), (80, 49)):
        events.extend([dict(frame=frame, action="key", key=key, down=True),
                       dict(frame=frame+1, action="key", key=key, down=False)])
    save(folder / "input.json", dict(schemaVersion=1, actions=events))
    command = [player, "--project", project, "--resource-root", folder, "--game-actions", folder / "input.json",
               "--fixed-frame-step", "--capture-fps", "60", "--smoke-frames", "137", "--width", "640",
               "--height", "360", "--runtime-report", folder / "runtime.json"]
    with (folder / "player.log").open("wb") as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=120, check=True)
    result = read(folder / "runtime.json")
    assert result["scene"] == "echo" and result["levelRevision"] == 4 and result["replayedActions"] == 6
    assert not result["scriptErrors"] and not result["presentationErrors"] and result["audioStarts"] == 2
    visits, counts = {}, {}
    for frame in result["routeFrames"]:
        assert not frame["loadError"] and not frame["scriptErrors"] and not frame["presentationErrors"]
        if frame["levelReference"] != "assets:/echo.azurelevel":
            continue
        tracks = [item for item in frame["animations"] if item["node"] == "pencil"]
        if not tracks:
            continue
        track, = tracks
        assert track["clip"] == clip
        position = track["time"] * 60
        local_frame = round(position)
        assert abs(local_frame-position) < 1e-3
        visit = visits.setdefault(frame["levelRevision"], {})
        assert local_frame not in visit or visit[local_frame] == frame["audioStarts"]
        visit[local_frame] = frame["audioStarts"]
        counts.setdefault(frame["levelRevision"], []).append(frame["audioStarts"])
    assert len(visits) == 2
    evidence = []
    for base, (revision, frames) in enumerate(visits.items()):
        assert all(i in frames for i in range(2, max(39, cue+2))), (revision, frames)
        assert all(n == base + int(i >= cue) for i, n in frames.items()), (revision, cue, frames)
        assert counts[revision] == sorted(counts[revision])
        evidence.append(dict(revision=revision, clip=clip, eventFrame=cue,
                             startsByFrame={k: frames[k] for k in sorted({12, 22, 23, 24, 37, 38, 39, cue})}))
    log = (folder / "player.log").read_text(encoding="utf-8")
    opened = [Path(line.split("Decoded source: ", 1)[1]) for line in log.splitlines() if "Decoded source: " in line]
    assert opened == [project.parent / "assets/pencil.wav"] * 2
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    return evidence


def open_actor(host):
    host.edit("document.open", path="assets:/echo.azurelevel")
    host.frames()
    host.edit("node.select", id="pencil")


def run(engine, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project = prepare_project(root)
    editor, player = engine / "bin/AzureRender.exe", engine / "bin/AzurePlayer.exe"
    before = playback(player, project, root / "before", 23, 0)
    source = project.parent / "assets/events/pencil.lua"
    original = digest(source)
    ref = "assets:/events/pencil.lua"
    with EditorHost(editor, project, root / "edit") as host:
        open_actor(host)
        previous = host.edit("asset.inspect", asset=ref)
        text = source.read_text(encoding="utf-8")
        assert text.count("lift = 23") == 1
        source.write_text(text.replace("lift = 23", "lift = 38"), encoding="utf-8")
        host.edit("content.directory", mount="assets", path="events", refresh=True)
        changed = host.edit("asset.inspect", asset=ref)
        assert previous["id"] == changed["id"] and previous["fingerprint"] != changed["fingerprint"]
        job = host.edit("asset.reimport", asset=ref, settings={}, baseFingerprint=changed["fingerprint"])["task"]
        deadline = time.monotonic() + 30
        while True:
            host.frames()
            status = next(row for row in host.edit("tasks.describe") if row["id"] == job)
            if status["state"] != "running":
                break
            assert time.monotonic() < deadline, status
        assert status["state"] == "completed", status
        host.edit("script.reload", backend="lua")
        host.edit("node.rename", value="铅笔抬起")
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor, project, root / "reopen") as host:
        open_actor(host)
        assert host.workspace()["selectedName"] == "铅笔抬起"
        target = host.edit("animation.seek", node="pencil", state="lift", time=38/60)["pencil"]
        assert target["clip"] == 0 and abs(target["time"]-38/60) < 1e-5
        assert host.edit("asset.inspect", asset=ref)["fingerprint"] == changed["fingerprint"]
    after = playback(player, project, root / "after", 38, 0)
    save(root / "summary.json", dict(source="clickheroine_rest_morning_010", motion=72, sampleRate=60,
         originalSha256=original, editedSha256=digest(source), modelSha256=digest(project.parent/"assets/pencil.gltf"),
         toneSha256=digest(project.parent/"assets/pencil.wav"), reimport=status["state"], before=before, after=after,
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    run(args.install.resolve(), args.output.resolve())

"""Restore source facial weights on the original penguin conversation's four body clips."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compile_performance(source, catalog, room, skeleton, calibration_file):
    from tools.npr_room.opening_face_layers import compile_face_program
    from tools.npr_room.story_face_probe import collect_sources
    graph = read(catalog/"source-lock/animation-graph.json")
    inventory = read(catalog/"source-lock/story-inventory.json")
    group = "smalltalk_05"
    rows = {i:inventory["commands"][i] for i in inventory["commandsByGroup"][group]}
    numbers = {int(row["FacialMotion"]) for row in rows.values()} - {-1}
    assets, routes = collect_sources(source, graph, numbers, ("Facial","Talk"))
    origins = dict(assets=assets,facialRoutes={str(k):v for k,v in routes.items()})
    names, tracks = compile_face_program(source,origins,graph,room/"assets/heroine/face.glb",skeleton)
    overlay = read(catalog/"story-motion-reference/opening-face/plank-layer/opening-face-with-plank.json")
    baseline = overlay["program"]
    if baseline["keys"] != tracks["keys"] or baseline["prefix"] != tracks["prefix"]:
        raise ValueError("Additive overlays require the same face skeleton and target order")
    for name in ("look","plank"):
        tracks[name] = baseline[name]
    # The imported eye clip uses linear interpolation between 60 Hz samples.
    for _, curve in tracks["look"]["eyes"]:
        if isinstance(curve, list):
            times,values,incoming,outgoing,steps = curve
            assert not any(steps)
            for index in range(len(times)-1):
                slope = (values[index+1]-values[index])/(times[index+1]-times[index])
                outgoing[index] = incoming[index+1] = slope
    calibration = read(calibration_file)
    if calibration["controller"] != graph["sourceSHA256"] or calibration["avatar"] != digest(source/"Assets/Avatar/CharacterAvatar.asset"):
        raise ValueError("The gaze calibration and room Avatar must match")
    hip_indices = {joint["index"] for target in tracks["plank"]["targets"] for joint in target["joints"]
                   if joint["prefix"].endswith('/Character_Hips"')}
    hip_index, = hip_indices
    tracks["plank"]["hipIndex"] = hip_index
    hips = []
    for index,sample in enumerate(calibration["samples"]):
        assert abs(sample["look"] - index/(len(calibration["samples"])-1)) < 1e-6
        q,t = sample["rotation"],sample["translation"]
        hips.append([-q["x"],-q["y"],q["z"],q["w"],t["x"],t["y"],-t["z"]])
    tracks["plank"]["gazeHips"] = hips
    look = {str(i):dict(scale=float(row["LookScale"]),seconds=float(row["LookSpeedSeconds"]),
                        ease=int(row["LookEaseType"])) for i,row in rows.items()}
    return dict(group=group,tracks=tracks,look=look), dict(origins=origins, rows=[
        dict(row=i,body=r["BodyMotion"],face=r["FacialMotion"],gaze=look[str(i)],mouth=r["Arg3"]=="0")
        for i,r in rows.items()], masks=[dict(name=r["m_Name"],mask=r["m_Mask"],weight=r["m_DefaultWeight"],
                                             blend=r["m_BlendingMode"]) for r in graph["layers"]])


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected one spoken-story integration point: {old}")
    return text.replace(old,new)


def integrate(script, settings, adapter):
    from tools.npr_room.story_chapters import lua_value
    start=script.index("function new_room_spoken_story(")
    stop=script.index("function new_birthday_story(",start)
    body=script[start:stop]
    for old,new in (
        ("progress, routes)","progress, routes, performance)"),
        ("body:begin(chapter)","body:begin(chapter)\n        if performance then performance:begin(chapter) end"),
        ("body:finish()","body:finish()\n        if performance then performance:finish() end"),
        ("function driver:motion(row) body:row(row) end","function driver:motion(row)\n        body:row(row)\n        if performance then performance:motion(row) end\n    end"),
        ("story:update(dt, advance)","story:update(dt, advance)\n        if performance then performance:update(dt,dialogue:speaking()) end")):
        body=replace_once(body,old,new)
    script=script[:start]+body+script[stop:]
    init="    local play = new_room_spoken_story(host, config.states, speeds, language, selectMotion, gate, config.routes)"
    script=replace_once(script,init,init[:-1]+", performance)")
    signature = "function new_room_smalltalk(host, config, speeds, language, selectMotion, random)"
    script=replace_once(script,signature,adapter+"\nlocal penguin_performance = "+lua_value(settings)+"\n"+
                        signature.replace("selectMotion, random","selectMotion, performance, random"))
    script=replace_once(script,"local smallTalk, smallSpeaking","local smallTalk, smallSpeaking, chapterPerformance")
    init="        smallTalk = new_room_smalltalk(self, smalltalk_config, opening_caption_speeds,"
    script=replace_once(script,init,"        chapterPerformance = new_spoken_chapter_performance(self, penguin_performance, idle_face_tracks)\n"+init)
    init="function() return translate(opening_tags) end, setHeroineState)"
    script=replace_once(script,init,init[:-1]+", chapterPerformance)")
    init="local idleFace = idle_face_tracks and new_story_face(self, idle_face_tracks)"
    script=replace_once(script,init,"local idleFace = chapterPerformance and chapterPerformance.idleFace or (idle_face_tracks and new_story_face(self, idle_face_tracks))")
    script=replace_once(script,"function update(dt)","function update(dt)\n    if chapterPerformance then chapterPerformance:tick(dt) end")
    # Use one clock for the always-running additive layer, including time outside this chapter.
    clock='clock = (clock + dt * config.plank.sampleRate) % #config.plank.frames'
    script=replace_once(script,clock,'clock = ((config.clockSeconds and config.clockSeconds() * config.plank.sampleRate) or (clock + dt * config.plank.sampleRate)) % #config.plank.frames')
    marker='    function face:finish(chapter, replay)'
    script=replace_once(script,marker,'    function face:isActive() return active end\n'+marker)
    script=replace_once(script,"        if not active then\n            if config.plank then", "        if not active and not config.persistentNeutral then\n            if config.plank then")
    script=replace_once(script,"            active = false\n            publish(dt)\n            return",
                        "            active, ending = false, false\n            if not config.persistentNeutral then publish(dt); return end")
    helper=Path(__file__).with_name("gaze-hips.lua").read_text(encoding="utf-8")
    script=replace_once(script,"local function story_plank_sample(config, clock)",helper+"\nlocal function story_plank_sample(config, clock, gaze)")
    original='values[channel] = string.format("%.9g", a[channel] + (b[channel] - a[channel]) * fraction)'
    script=replace_once(script,original,'values[channel] = a[channel] + (b[channel] - a[channel]) * fraction')
    original='        samples[index] = '
    script=replace_once(script,original,'        if config.hipIndex == index and gaze and gaze > 0 then values = apply_gaze_hips(values,config.gazeHips,gaze) end\n'
                        +'        for i = 1,7 do values[i] = string.format("%.9g", values[i]) end\n'+original)
    script=replace_once(script,"return function(dt, morphs, offsets)","return function(dt, morphs, offsets, gaze)")
    script=replace_once(script,"story_plank_sample(config.plank, clock)","story_plank_sample(config.plank, clock, gaze)")
    script=replace_once(script,"publish(dt, morphs, offsets)","publish(dt, morphs, offsets, look)")
    return script


def stage(room, source, catalog, pipeline, skeleton, output, calibration, base_face=None):
    sys.path.insert(0, str(pipeline))
    from tools.build_face_sdf import parse_glb, write_glb
    from tools.npr_room.catalog_storage import publish_directory
    from tools.npr_room.room_geometry import copy_room_asset
    from tools.npr_room.skinned_mesh_export import UnityScene
    from tools.npr_room.story_body_morphs import append_weights
    if output.exists() or output.is_relative_to(room) or room.is_relative_to(output):
        raise ValueError("Expected a new independent room output")
    receipt = read(room / "smalltalk-penguin-receipt.json")
    controller = read(catalog / "source-lock/animation-graph.json")
    if (digest(source/controller["source"]) != controller["sourceSHA256"]
            or digest(catalog/"source-lock/animation-graph.json") != receipt["sourcePose"]["graphSHA256"]):
        raise ValueError("The staged room and the original controller must match")
    if digest(source/"Assets/Avatar/CharacterAvatar.asset") != receipt["sourcePose"]["avatarSHA256"]:
        raise ValueError("The room must use the source CharacterAvatar")
    face = Path("assets/heroine/face.glb")
    document, body = parse_glb(room/face)
    locked = receipt["parts"]["face"]["sha256"]
    if digest(room/face) != locked:
        if not base_face or digest(base_face) != locked:
            raise ValueError("The extended room requires the original seven-part face as a reference")
        base, prefix = parse_glb(base_face)
        for field in ("animations","accessors","bufferViews"):
            if document[field][:len(base[field])] != base[field]:
                raise ValueError(f"The room changed original {field}")
        if not body.startswith(prefix) or any(document.get(k)!=v for k,v in base.items()
                                               if k not in ("animations","accessors","bufferViews","buffers")):
            raise ValueError("Expected the same face with appended animation data")
    index, = [n for n, v in enumerate(document["nodes"]) if v.get("name")=="Face" and "mesh" in v]
    binary = bytearray(body)
    records = {}
    for binding in receipt["bindings"].values():
        i = binding["clip"]
        if i in records:
            continue
        clip = document["animations"][i]
        relative = "Assets/AnimationClip/" + clip["name"] + ".anim"
        path = source / relative
        states = [s for s in controller["states"].values() if s["m_Name"] == binding["name"].split(".")[-1]]
        if not states or any(controller["externalAssets"][s["m_Motion"]["guid"]] != [relative] for s in states):
            raise ValueError(f"Controller state and clip disagree at {relative}")
        unity = UnityScene(path).read(7400000)
        records[i] = dict(name=clip["name"], source=relative, sha256=digest(path),
                          **append_weights(document, binary, clip, unity, index))
    if len(records) != 4:
        raise ValueError("Expected idle, start, loop and end clips")
    performance, sources = compile_performance(source,catalog,room,skeleton,calibration)
    document["buffers"][0]["byteLength"] = len(binary)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        tmp = Path(tmp)
        target = tmp/"room"
        shutil.copytree(room, target, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        model = tmp/"face.glb"
        write_glb(model, document, bytes(binary))
        model.replace(target/face)
        script = target/"assets/pomodoro.lua"
        text = integrate(script.read_text(encoding="utf-8"), performance,
                         Path(__file__).with_name("spoken-performance.lua").read_text(encoding="utf-8"))
        script.write_text(text,encoding="utf-8",newline="\n")
        evidence = dict(chapter=sources, script=digest(script), sourceFace=digest(room/face), outputFace=digest(target/face),
                        graph=digest(source/controller["source"]), avatar=receipt["sourcePose"]["avatarSHA256"],
                        body=records,calibration=digest(calibration),lockedFace=locked)
        (target/"penguin-layer-receipt.json").write_text(json.dumps(evidence,indent=2)+"\n",encoding="utf-8")
        publish_directory(target, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("room","source","catalog","pipeline","skeleton","output","calibration"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--base-face",type=Path)
    stage(**{k:v.resolve() if v else None for k,v in vars(parser.parse_args()).items()})

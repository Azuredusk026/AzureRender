"""Prepare and assemble additional source Humanoid body clips for Room."""

from copy import deepcopy
import gzip
import json
from math import ceil, isfinite, isclose
from pathlib import Path
import re

import yaml

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.compile_room_body_states import compile_body_states
from tools.npr_room.humanoid_clip_export import append_humanoid_clip, bind_source_nodes
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.room_geometry import HEROINE_PARTS
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.skinned_mesh_export import GUID_SCALAR, SCENE_LOADER, UnityScene
from tools.npr_room.smalltalk_room import prepare_pose_batch
from tools.npr_room.story_body_morphs import append_weights
from tools.npr_room.verify_timer_motion import verify


def read(path):
    return json.loads(path.read_bytes())


CLIP_FIELD = re.compile(r"(?m)^  ([A-Za-z_][A-Za-z_0-9]*):")
FLOAT_ITEM = re.compile(r"(?m)^  - ")
FLOAT_ATTRIBUTE = re.compile(r"(?m)^    attribute: (.+)$")


def face_curve_block(block):
    items = list(FLOAT_ITEM.finditer(block))
    if not items:
        return block
    selected = []
    for i, item in enumerate(items):
        end = items[i+1].start() if i+1 < len(items) else len(block)
        value = block[item.start():end]
        attribute = FLOAT_ATTRIBUTE.search(value)
        if attribute is None:
            return block
        name = attribute[1]
        if name.startswith(("'", '"')):
            name = yaml.load(name, Loader=SCENE_LOADER)
        if not isinstance(name, str):
            return block
        if name.startswith("blendShape."):
            selected.append(value)
    return "  m_FloatCurves:\n" + "".join(selected) if selected else "  m_FloatCurves: []\n"


def read_body_clip(path, *, face=False):
    scene = UnityScene(path)
    _, start, end = scene.documents[7400000]
    source = scene.serialized[start:end]
    fields = list(CLIP_FIELD.finditer(source))
    required = {"m_Name", "m_SampleRate", "m_AnimationClipSettings"}
    required.update(("m_FloatCurves", "m_ClipBindingConstant") if face else ("m_Events",))
    blocks = {}
    for i, field in enumerate(fields):
        name = field[1]
        if name not in required:
            continue
        stop = fields[i+1].start() if i+1 < len(fields) else len(source)
        block = source[field.start():stop]
        if name in blocks:
            return scene.read(7400000)
        blocks[name] = face_curve_block(block) if name == "m_FloatCurves" else block
    if blocks.keys() != required:
        return scene.read(7400000)
    projection = source[:fields[0].start()] + "".join(blocks.values())
    protected_guids = GUID_SCALAR.sub(lambda match: '"' + match[1] + '"', projection)
    return next(iter(yaml.load(protected_guids, Loader=SCENE_LOADER).values()))


def source_clips(source, controller, assembly, selected, *, reserved_labels=()):
    source = source.resolve(strict=True)
    if digest(source / controller["source"]) != controller["sourceSHA256"]:
        raise ValueError("The registered body controller changed")
    rows = {row["id"]: row for row in assembly["layers"]["Base Layer"]}
    result = {}
    reserved = set(reserved_labels)
    filenames = set()
    for state in selected:
        row = rows[state]
        motion = controller["states"][state]["m_Motion"]
        guid = motion.get("guid")
        if row["bodyNativeAssembly"]["status"] != "clip-pending" or motion["fileID"] != 7400000:
            raise ValueError(f"Expected an unconverted source motion: {row['path']}")
        relative, = controller["externalAssets"][guid]
        path = (source / relative).resolve(strict=True)
        if path.suffix != ".anim" or not path.is_relative_to(source / "Assets/AnimationClip"):
            raise ValueError(f"Unexpected body motion source: {relative}")
        meta = path.with_name(path.name + ".meta")
        identity = META_GUID.search(meta.read_text(encoding="utf-8-sig"))
        if not identity or identity[1].lower() != guid or row["clipReference"] != guid:
            raise ValueError(f"Moved body source identifier: {relative}")
        clip = read_body_clip(path)
        clock = clip["m_AnimationClipSettings"]
        name, source_name = path.stem, clip["m_Name"]
        if name in reserved:
            name += "-" + guid
        if (path.name in filenames or name in result or name in reserved
                or not isinstance(source_name, str) or not source_name):
            raise ValueError(f"Duplicate or ambiguous body motion name: {relative}")
        filenames.add(path.name)
        result[name] = {
            "stateFileID": state, "guid": guid, "source": relative, "sourceSHA256": digest(path),
            "sourceClipName": source_name,
            "metadataSHA256": digest(meta), "loop": bool(clock["m_LoopTime"]),
            "seconds": clock["m_StopTime"] - clock["m_StartTime"], "rate": clip["m_SampleRate"],
            "sourceEvents": [{"name": event["functionName"], "seconds": event["time"]}
                             for event in clip["m_Events"]],
        }
    if not result:
        raise ValueError("Select at least one unconverted source body state")
    return result


def prepare(source, graph_path, assembly_path, selected, rig, layout, output, batch, *, frame_limit=0, reserved_labels=()):
    if type(frame_limit) is not int or frame_limit < 0:
        raise ValueError("Expected a nonnegative sample frame limit")
    origin = source_clips(source, read(graph_path), read(assembly_path), selected, reserved_labels=reserved_labels)
    avatar = read(rig)["avatar"]
    avatar_path = source / "Assets/Avatar" / Path(avatar).name
    if not avatar_path.resolve(strict=True).is_relative_to(source.resolve() / "Assets/Avatar"):
        raise ValueError("Avatar must resolve within the registered source asset directory")
    avatar_sha = prepare_pose_batch(source, [row["source"] for row in origin.values()], rig, layout, output, batch)
    settings_path = output / f"timer-voice-rig-{batch}.json"
    write(settings_path, {**read(settings_path), "maxFramesPerChunk": frame_limit,
                          "clipLabels": list(origin),
                          "sourceClipNames": [row["sourceClipName"] for row in origin.values()]})
    result = {"rigSHA256": digest(rig), "avatarSHA256": avatar_sha,
              "avatarMetadataSHA256": digest(avatar_path.with_name(avatar + ".meta")),
              "controllerIndexSHA256": digest(graph_path), "sourceAssemblySHA256": digest(assembly_path),
              "sources": origin}
    write(output / "source-body-batch.json", result)
    return result


def verified_samples(samples, records, version):
    clips = samples["clips"]
    if (samples["version"] != version or len(clips) != len(records)
            or {clip["name"] for clip in clips} != records.keys()):
        raise ValueError("Expected the locked Unity sampler and requested body clips")
    for clip in clips:
        source = records[clip["name"]]
        source_name = source.get("sourceClipName", clip["name"])
        imported = clip.get("sourceName")
        allowed_names = (source_name, clip["name"], Path(source.get("source", "")).stem)
        if ((source_name != clip["name"] and not imported)
                or (imported is not None and imported not in allowed_names)):
            raise ValueError(f"Changed imported clip name: {clip['name']}")
        times = [frame["time"] for frame in clip["frames"]]
        if (not clip["human"] or not isfinite(clip["rate"]) or clip["rate"] <= 0
                or clip["rate"] != source["rate"] or not isfinite(clip["length"]) or clip["length"] <= 0
                or not isclose(clip["length"], source["seconds"], abs_tol=1/clip["rate"]+1e-6)
                or not times or times[0] != 0 or not isclose(times[-1], clip["length"], abs_tol=1e-6)
                or any(not isfinite(time) for time in times)
                or any(a >= b for a, b in zip(times, times[1:]))):
            raise ValueError(f"Invalid sample clock: {clip['name']}")
        intervals = ceil(clip["length"] * clip["rate"] - 1e-4)
        if (len(times) != intervals + 1
                or any(not isclose(time, index / clip["rate"], abs_tol=1e-6)
                       for index, time in enumerate(times[:-1]))):
            raise ValueError(f"Invalid sample cadence: {clip['name']}")
    return clips


def sample_batches(path, records, version):
    if not records:
        raise ValueError("Expected source records for the body samples")
    if path.suffix == ".gz":
        with gzip.open(path, "rt", encoding="utf-8") as stream:
            clips = verified_samples(json.load(stream), records, version)
        yield {"file": path.name, "sha256": digest(path)}, clips
        return

    index = read(path)
    limit = index["frameLimit"]
    if index["schemaVersion"] != 1 or index["version"] != version or type(limit) is not int or limit < 1:
        raise ValueError("Invalid body sample chunk index")
    root = path.resolve(strict=True).parent
    remaining = dict(records)
    for batch in index["chunks"]:
        file = (root / batch["file"]).resolve(strict=True)
        names = batch["clips"]
        if (file.parent != root or file.name != batch["file"] or file.suffix != ".gz"
                or file.stat().st_size != batch["bytes"] or digest(file) != batch["sha256"]):
            raise ValueError(f"Changed body sample chunk: {batch['file']}")
        if not names or len(set(names)) != len(names) or not remaining.keys() >= set(names):
            raise ValueError("Body sample chunk has repeated or unexpected clips")
        with gzip.open(file, "rt", encoding="utf-8") as stream:
            clips = verified_samples(json.load(stream), {name: remaining.pop(name) for name in names}, version)
        frames = sum(len(clip["frames"]) for clip in clips)
        if [clip["name"] for clip in clips] != names or frames != batch["frames"] or frames > limit:
            raise ValueError("Body sample chunk order or size differs from its index")
        yield {"file": file.name, "sha256": batch["sha256"]}, clips
        del clips
    if remaining:
        raise ValueError("Body sample chunks are incomplete")


def append_parts(current, candidate, rig, batches, sources):
    order, models, parts, motions, evidence = None, {}, {}, {}, []
    digest_map = read(current / "face-runtime-bindings.json")
    for part in HEROINE_PARTS:
        relative = Path("assets/heroine") / (part + ".glb")
        original = current / relative
        if digest(original) != digest_map[part]:
            raise ValueError(f"Changed source actor part: {part}")
        document, payload = parse_glb(original)
        animations = [row["name"] for row in document["animations"]]
        if order is not None and order != animations:
            raise ValueError("Character parts require matching clip orders")
        order = animations
        models[part] = (document, bytearray(payload), bind_source_nodes(document, rig), candidate / relative)
        parts[part] = {"channels": {}}
    for batch, clips in batches:
        evidence.append(batch)
        for clip in clips:
            name = clip["name"]
            motions[name] = {**sources[name], "clipIndex": len(order) + len(motions),
                             "name": name, "seconds": clip["length"], "sampleCount": len(clip["frames"])}
            track_cache = {}
            for part, (document, binary, mapping, _) in models.items():
                parts[part]["channels"][name] = append_humanoid_clip(document, binary, mapping, clip,
                                                                    track_cache=track_cache)
        del clip, clips
    for part, (document, binary, _, output) in models.items():
        document["buffers"][0]["byteLength"] = len(binary)
        temporary = output.with_suffix(".new")
        write_glb(temporary, document, bytes(binary))
        temporary.replace(output)
        parts[part]["sha256"] = digest(output)
    return len(order), parts, motions, evidence


def complete_face(source, candidate, motions):
    path = candidate / "assets/heroine/face.glb"
    gltf, payload = parse_glb(path)
    target, = [index for index, node in enumerate(gltf["nodes"]) if node["name"] == "Face" and "mesh" in node]
    binary, report = bytearray(payload), {}
    for name, row in motions.items():
        raw = source / row["source"]
        if digest(raw) != row["sourceSHA256"]:
            raise ValueError(f"Changed body clip face curves: {name}")
        clip = read_body_clip(raw, face=True)
        if clip["m_Name"] != row.get("sourceClipName", name):
            raise ValueError(f"Changed face curve source identity: {name}")
        report[name] = append_weights(gltf, binary, gltf["animations"][row["clipIndex"]],
                                      {**clip, "m_Name": name}, target)
    gltf["buffers"][0]["byteLength"] = len(binary)
    temporary = path.with_suffix(".new")
    write_glb(temporary, gltf, bytes(binary))
    temporary.replace(path)
    return report


def refresh_body_counts(assembly, clip_count):
    rows = assembly["layers"]["Base Layer"]
    summary = assembly["summary"]["Base Layer"]
    summary["directClipReferencesMatched"] = sum(bool(row["mountedClips"]) for row in rows)
    summary["nativeRenderedStateIdentities"] = sum(
        any(field in row["bodyNativeAssembly"] for field in ("observedEntryFrame", "previousObservedEntryFrame"))
        for row in rows
    )
    assembly["uniqueReferenceClips"] = len({clip["sourceSHA256"] for row in rows for clip in row["mountedClips"]})
    assembly["clipCountPerPart"] = {part: clip_count for part in HEROINE_PARTS}


def assemble(source, current, graph_path, assembly_path, existing_clips, rig_path, probe, samples_path,
             unity_version, output, *, base_graph=None):
    receipt = read(probe / "source-body-batch.json")
    if (receipt["controllerIndexSHA256"] != digest(graph_path)
            or receipt["sourceAssemblySHA256"] != digest(assembly_path)
            or receipt["rigSHA256"] != digest(rig_path)):
        raise ValueError("Inputs differ from the body sampling receipt")
    assembly = deepcopy(read(assembly_path))
    rig = read(rig_path)["nodes"]
    with room_copy(current, output) as candidate:
        batches = sample_batches(samples_path, receipt["sources"], unity_version)
        first_index, parts, motions, evidence = append_parts(current, candidate, rig, batches, receipt["sources"])
        face = complete_face(source, candidate, motions)
        parts["face"]["sha256"] = digest(candidate / "assets/heroine/face.glb")
        write(candidate / "body-new-pose-receipt.json",
              {"rigSHA256": receipt["rigSHA256"], "parts": parts, "motions": motions,
               "sampleBatches": evidence})
        verified = verify(candidate, samples_path.parent, rig_path, "body-new-pose-receipt.json")
        write(candidate / "face-runtime-bindings.json", {part: fields["sha256"] for part, fields in parts.items()})
        rows = assembly["layers"]["Base Layer"]
        by_guid = {row["guid"]: row for row in motions.values()}
        for row in rows:
            motion = by_guid.get(row["clipReference"])
            if motion:
                row["mountedClips"] = [{"clipIndex": motion["clipIndex"], "source": motion["source"],
                                        "sourceSHA256": motion["sourceSHA256"], "part": "batch"}]
        lookup = {int(index):value for index,value in read(existing_clips).items()}
        lookup.update({state["clipIndex"]:state for state in motions.values()})
        graph = candidate / "assets/heroine/humanoid-motion.json"
        reference_graph = graph if base_graph is None else base_graph
        base_graph_sha = digest(reference_graph)
        compiled, evidence = compile_body_states(read(reference_graph), read(graph_path), rows, lookup)
        for row in rows:
            old = row["bodyNativeAssembly"]
            row["bodyNativeAssembly"] = evidence[row["id"]]
            earlier_frame = old.get("observedEntryFrame", old.get("previousObservedEntryFrame"))
            if earlier_frame is not None:
                row["bodyNativeAssembly"]["previousObservedEntryFrame"] = earlier_frame
        summary = assembly["summary"]["Base Layer"]
        summary["nativeMountedBySourceIdentity"] = sum(row["status"] == "mounted" for row in evidence.values())
        summary["nativeTimeMappedEdges"] = sum("native" in edge for row in evidence.values()
                                               for edge in row["sourceTransitions"])
        refresh_body_counts(assembly, first_index + len(motions))
        write(graph, compiled)
        write(candidate / "room-390-body-assembly.json", assembly)
        result = {"motions": motions, "parts": parts, "bodyPoseComparison": verified, "faceCurves": face,
                  "sourceReceiptSHA256": digest(probe / "source-body-batch.json"),
                  "graphSHA256": digest(graph),
                  "baseGraphSHA256": base_graph_sha}
        write(candidate / "body-conversion-receipt.json", result)
    return result

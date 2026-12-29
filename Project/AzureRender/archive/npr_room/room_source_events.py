"""Compile locked Room source animation events onto native clip clocks."""

from collections import Counter
import math

from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_body_clips import read_body_clip


def compile_event_tracks(source, inventory, assembly, bindings, controller):
    source = source.resolve(strict=True)
    clip_root = source / "Assets/AnimationClip"
    controller_path = (source / controller["source"]).resolve(strict=True)
    if (not controller_path.is_relative_to(source)
            or digest(controller_path) != controller["sourceSHA256"]
            or controller["sourceSHA256"] != inventory["sourceControllerSHA256"]):
        raise ValueError("The locked Room animation controller changed")
    clips = {}
    for row in assembly["layers"]["Base Layer"]:
        native = row.get("bodyNativeAssembly", {})
        guid, index = native.get("clipReference"), native.get("clipIndex")
        if not guid or index is None:
            continue
        by_index = clips.setdefault(guid, {})
        by_index.setdefault(index, []).append(native["nativeState"])

    tracks, details = [], {}
    names = Counter()
    for guid, row in inventory["clips"].items():
        if not row["events"]:
            continue
        owners = clips.get(guid, {})
        if len(owners) != 1:
            raise ValueError(f"Event source needs one native clip: {guid}")
        (index, states), = owners.items()
        info = bindings[str(index)]
        original = (source / row["file"]).resolve(strict=True)
        if not original.is_relative_to(clip_root) or digest(original) != row["sha256"]:
            raise ValueError(f"Locked event source changed: {row['file']}")
        clip = read_body_clip(original)
        if clip["m_Name"] != row["sourceName"] or clip["m_Events"] != row["events"]:
            raise ValueError(f"Source event payload changed: {row['file']}")
        speed = 1.0
        if info["name"].startswith("room-clip-speed-"):
            record = controller["states"][info["stateFileID"]]
            speed = float(record["m_Speed"])
            if record["m_Motion"]["guid"] != guid or not math.isfinite(speed) or speed <= 0:
                raise ValueError(f"Clip retime does not match its source: {guid}")
        duration = info["seconds"]
        records = []
        previous = 0
        for ordinal, item in enumerate(clip["m_Events"]):
            at = item["time"] / speed
            if not math.isfinite(at) or not previous <= at <= duration:
                raise ValueError(f"Event clock falls outside its native track: {guid} [{ordinal}]")
            name = item["functionName"]
            records.append({"name": name, "source": guid, "ordinal": ordinal, "sourceSeconds": item["time"],
                            "seconds": at, "intParameter": item["intParameter"],
                            "floatParameter": item["floatParameter"], "data": item["data"],
                            "objectReferenceParameter": item["objectReferenceParameter"],
                            "messageOptions": item["messageOptions"]})
            names[name] += 1
            previous = at
        if index in details:
            raise ValueError(f"Multiple sources target native clip {index}")
        tracks.append({"clip": index, "duration": duration, "events": records})
        details[index] = {"name": row["sourceName"], "guid": guid, "sourceFile": row["file"],
                          "sourceSHA256": row["sha256"], "states": sorted(states), "rate": speed}
    return sorted(tracks, key=lambda row: row["clip"]), details, dict(names)

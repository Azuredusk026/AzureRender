"""Transfer an authored linear transform clip into a Room window GLB."""

import math
from struct import pack

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.skinned_mesh_export import add_accessor


def named_linear_translation(clip):
    if any(clip.get(field) for field in ("m_RotationCurves", "m_CompressedRotationCurves",
                                        "m_EulerCurves", "m_ScaleCurves", "m_FloatCurves",
                                        "m_PPtrCurves", "m_Events")):
        raise ValueError("The window animation needs another curve channel or an event")
    track, = clip["m_PositionCurves"]
    keys = track["curve"]["m_Curve"]
    clock = [float(key["time"]) for key in keys]
    settings = clip["m_AnimationClipSettings"]
    if (len(clock) < 2 or clock[0] != 0 or settings["m_StartTime"] != 0
            or not all(map(math.isfinite, clock)) or not settings["m_LoopTime"]
            or clock[-1] != settings["m_StopTime"] or any(a >= b for a, b in zip(clock, clock[1:]))):
        raise ValueError("Expected a finite elapsed clock from the looping window clip")
    positions = [tuple(float(key["value"][axis]) for axis in "xyz") for key in keys]
    if not all(map(math.isfinite, (value for position in positions for value in position))):
        raise ValueError("Nonfinite window translation")
    for index, (before, after) in enumerate(zip(keys, keys[1:])):
        if before["weightedMode"] or after["weightedMode"]:
            raise ValueError("The window translation uses weighted tangents")
        length = clock[index + 1] - clock[index]
        for axis, first, last in zip("xyz", positions[index], positions[index + 1], strict=True):
            expected = (last - first) / length
            for slope in (before["outSlope"][axis], after["inSlope"][axis]):
                slope = float(slope)
                if math.isinf(slope) and first == last:
                    continue
                if not math.isclose(slope, expected, abs_tol=1e-6):
                    raise ValueError("The window translation is nonlinear")
    return track["path"], clock, [(x, y, -z) for x, y, z in positions]


def animated_mesh(source, output, clip, mesh_relative_matrix):
    document, payload = parse_glb(source)
    if document.get("animations"):
        raise ValueError("Expected a window mesh with an unused animation table")
    path, clock, values = named_linear_translation(clip)
    if not path or "/" in path:
        raise ValueError("Expected one direct motion node under the authored window actor")
    scene = document["scenes"][document.get("scene", 0)]
    source_mesh_root, = scene["nodes"]
    original = document["nodes"][source_mesh_root]
    if any(field in original for field in ("matrix", "translation", "rotation", "scale")):
        raise ValueError("Expected position and scale to be supplied by the RoomScene instance")
    original["matrix"] = mesh_relative_matrix
    motion = len(document["nodes"])
    document["nodes"].append({"name": path, "children": [source_mesh_root]})
    scene["nodes"] = [motion]
    binary = bytearray(payload)
    times = add_accessor(document, binary, pack(f"<{len(clock)}f", *clock), len(clock), "SCALAR", 5126)
    document["accessors"][times].update(min=[clock[0]], max=[clock[-1]])
    coordinates = pack(f"<{len(values) * 3}f", *(value for point in values for value in point))
    output_keys = add_accessor(document, binary, coordinates, len(values), "VEC3", 5126)
    document["animations"] = [{"name": clip["m_Name"], "channels": [
        {"sampler": 0, "target": {"node": motion, "path": "translation"}}
    ], "samplers": [{"input": times, "output": output_keys, "interpolation": "LINEAR"}]}]
    document["buffers"][0]["byteLength"] = len(binary)
    write_glb(output, document, bytes(binary))
    return {"clip": clip["m_Name"], "motionNode": path, "times": clock, "positions": values}

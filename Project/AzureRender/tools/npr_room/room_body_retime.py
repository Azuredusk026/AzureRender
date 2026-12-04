"""Bake a constant source state speed into its native clip clock."""

from copy import deepcopy
from math import isfinite
from struct import iter_unpack, pack

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.room_geometry import HEROINE_PARTS
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.npr_room.verify_timer_motion import accessor


def retime_animation(document, binary, index, name, rate):
    if not isfinite(rate) or rate <= 0:
        raise ValueError("Expected a positive constant body playback rate")
    if any(row["name"] == name for row in document["animations"]):
        raise ValueError("Retimed body animation already exists")
    motion = deepcopy(document["animations"][index])
    motion["name"] = name
    clocks = {}
    for sampler in motion["samplers"]:
        if sampler.get("interpolation", "LINEAR") not in ("LINEAR", "STEP"):
            raise ValueError("Retiming requires a linear or step sample clock")
        previous = sampler["input"]
        if previous not in clocks:
            times = [sample[0] / rate for sample in accessor(document, binary, previous, 1)]
            data = pack(f"<{len(times)}f", *times)
            packed_times = [time for time, in iter_unpack("<f", data)]
            if (not packed_times or packed_times[0] != 0 or not all(map(isfinite, packed_times))
                    or any(a >= b for a, b in zip(packed_times, packed_times[1:]))):
                raise ValueError("Expected an elapsed body clip clock")
            clock = add_accessor(document, binary, data, len(times), "SCALAR", 5126)
            document["accessors"][clock].update(min=[0], max=[packed_times[-1]])
            clocks[previous] = clock
        sampler["input"] = clocks[previous]
    document["animations"].append(motion)
    return len(document["animations"])-1


def retime_parts(room, original, name, rate):
    index = None
    staged = {}
    try:
        for role in HEROINE_PARTS:
            path = room / "assets/heroine" / (role + ".glb")
            document, payload = parse_glb(path)
            binary = bytearray(payload)
            variant = retime_animation(document, binary, original, name, rate)
            if index is not None and index != variant:
                raise ValueError("Retimed animation ordering differs between body parts")
            index = variant
            document["buffers"][0]["byteLength"] = len(binary)
            temporary = path.with_suffix(".new-glb")
            staged[temporary] = path
            write_glb(temporary, document, bytes(binary))
        for temporary, path in staged.items():
            temporary.replace(path)
    finally:
        for temporary in staged:
            temporary.unlink(missing_ok=True)
    return index

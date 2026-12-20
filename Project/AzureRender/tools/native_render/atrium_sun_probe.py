"""Verify a uniform visibility term before deriving a local scene-light binding."""
import copy
import hashlib
import math
import struct
import zlib

from .atrium_lighting_profile import read, require


TARGETS = (8879, 8890)
READERS = (8912, 8927, 8944)
PIXELS = 2560 * 1440
LIGHT_PROGRAM = "ec0f0876c321e491a5763672ad48baf1ccf00d56841cde617857568f0f9218fe"
ASSEMBLY = "1c3eb0a55cbd822d4500636d847f5366b4058750df5e4918386f05822ccfd73b"
LIGHT_CONSTANTS = "f246f3f80183ededb0863eaab7dee59e49d556cbfb6c1aeab8bd77afbc9c4338"
SELECTOR = "60a8bd0378d24bfdce8e5a1d6f86f3e9257c433484e6713a7a38b7d6e912e29c"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verified_file(root, ref, name, limit):
    require(type(ref) is list and len(ref) == 3 and ref[0] == name
            and isinstance(ref[1], int) and 0 < ref[1] <= limit, "Unexpected source reference")
    path = root / name
    require(path.resolve().parent == root.resolve() and path.stat().st_size == ref[1],
            "Visibility input missing or resized")
    raw = path.read_bytes()
    require(sha(raw) == ref[2], "Visibility input changed")
    return raw


def zero_term(payload, pixels):
    decoder = zlib.decompressobj()
    raw = decoder.decompress(payload, 2 * pixels + 1)
    require(decoder.eof and not decoder.unused_data and len(raw) == 2 * pixels and pixels > 0,
            "Expected one complete RG8 plane")
    require(raw == bytes((0, 255)) * pixels, "Visibility cannot be reduced to a constant")
    return sha(raw)


def branch(root, stage):
    require(stage["binary"] == LIGHT_PROGRAM, "Unexpected lighting program")
    ps = verified_file(root, stage["program"], "8912-ps.txt", 256 * 1024)
    require(sha(ps) == ASSEMBLY, "Different visibility branch")
    # The known shader reads t8.x, enters the main-light branch above .001
    # and otherwise clears the direct term. cb4[1].x selects this branch.
    lamp = verified_file(root, stage["buffers"]["3"], "8912-ps3.cb", 32864)
    mode = verified_file(root, stage["buffers"]["4"], "8912-ps4.cb", 64)
    require(sha(lamp) == LIGHT_CONSTANTS and sha(mode) == SELECTOR
            and struct.unpack_from("<I", mode, 16)[0] == 1, "Different lighting selector")
    direction = struct.unpack_from("<3f", lamp)
    radiance = struct.unpack_from("<3f", lamp, 16)
    return direction, radiance


def proof(root):
    data = read(root / "receipt.json")
    require(data["status"] == "passed" and data["frame"] == 3534 and not data["warnings"],
            "Invalid capture report")
    usage = [[k, "ResourceUsage.ColorTarget"] for k in TARGETS]
    usage.extend([k, "ResourceUsage.PS_Resource"] for k in READERS)
    require(data["usage"] == usage, "Visibility producer or consumer changed")
    evidence = {}
    for event in TARGETS + READERS:
        row = data["events"][str(event)]
        shader = row["stages"][f"{event}-ps"]
        if event in TARGETS:
            require(row["targets"] == ["ResourceId::15745"], "Wrong visibility writer")
        else:
            require(shader["resources"]["8"] == ["15745", "R8G8_UNORM", 2560, 1440, 1],
                    "Unexpected visibility binding")
        mask = row["shadow"]
        require(mask["channels"] == [{"0": PIXELS}, {"255": PIXELS}]
                and mask["bytes"] == 2 * PIXELS, "Non-uniform source")
        if event in (*TARGETS, READERS[0]):
            stream = verified_file(root, mask["file"], f"{event}-visibility.rg8.z", 2 * PIXELS + 64)
            require(zero_term(stream, PIXELS) == mask["digest"], "Sample digest mismatch")
        require(not evidence or mask["digest"] == evidence[str(TARGETS[0])]["visibility"],
                "Visibility changed between passes")
        evidence[str(event)] = dict(visibility=mask["digest"], program=shader["binary"])
    direction, radiance = branch(root, data["events"]["8912"]["stages"]["8912-ps"])
    return dict(events=evidence, direction=list(direction), radiance=list(radiance),
                receiverCount=PIXELS, channel=0, visibility=0.0, constants=LIGHT_CONSTANTS,
                selector=SELECTOR, instructions=ASSEMBLY)


def agrees(vector, reference):
    return len(vector) == len(reference) == 3 and all(
        math.isclose(a, b, abs_tol=1e-6, rel_tol=0) for a, b in zip(vector, reference))


def surface_key(level, direction, radiance):
    lamps = [lamp for lamp in level["lights"] if lamp["id"] == "native-environment-key"]
    require(len(lamps) == 1, "Missing or duplicate surface key")
    lamp = lamps[0]
    shape = lamp["shape"]
    require(lamp["enabled"] is True and shape["type"] == "directional"
            and shape["receivers"] == dict(schemaVersion=1, surfaces=True, characters=False),
            "Expected a surface-only directional key")
    energy = lamp["intensity"]
    require(energy > 0 and agrees([v * energy for v in lamp["color"]], radiance)
            and agrees(shape["direction"], direction), "Source light mismatch")
    return lamp


def derive(level, root):
    """Derive the constant for this capture only. No visibility texture is exported."""
    evidence = proof(root)
    scene = copy.deepcopy(level)
    lamp = surface_key(scene, evidence["direction"], evidence["radiance"])
    evidence["intensity"] = lamp["intensity"]
    lamp["intensity"] *= evidence["visibility"]
    return scene, evidence

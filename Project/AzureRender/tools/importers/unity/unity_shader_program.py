"""Isolated, read-only reflection of Unity D3D11 programs. No bytecode is published."""
from hashlib import sha256
import ctypes
import json
import struct
import subprocess
import sys


def inspect_program(raw, name, limit, kind="sky"):
    result = subprocess.run([sys.executable, "-B", __file__, name, str(limit), kind],
                            input=raw, capture_output=True, timeout=30)
    if result.returncode:
        raise ValueError(f"Failed to read Unity {kind} program: " + result.stderr.decode(errors="replace")[-640:])
    return json.loads(result.stdout)


def literal(token):
    if token.startswith("l(") and token.endswith(")"):
        try:
            values = list(map(float, token[2:-1].split(",")))
        except ValueError:
            return None
        if len(values) in (1, 4):
            return values * 4 if len(values) == 1 else values
    return None


def bindings(names, parameters, *, packed=False):
    symbols = {index: name for name, index in names}
    textures = {"t" + str(q["m_Index"]): symbols[q["m_NameIndex"]] for q in parameters["m_TextureParams"]}
    slots = {q["m_NameIndex"]: q["m_Index"] for q in parameters["m_ConstantBufferBindings"]}
    colors = {}
    for cb in parameters["m_ConstantBuffers"]:
        slot = slots.get(cb["m_NameIndex"])
        if slot is None:
            continue
        for field in cb["m_VectorParams"]:
            index, channel = divmod(field["m_Index"], 16)
            size = field.get("m_Dim", 1)
            if not channel and (not packed or size >= 3):
                colors[f"cb{slot}[{index}]"] = symbols[field["m_NameIndex"]]
            if packed and size == 1 and not channel % 4:
                lane = "xyzw"[channel // 4]
                colors[f"cb{slot}[{index}].{lane}"] = symbols[field["m_NameIndex"]]
    return textures, colors


def fragment(data, index):
    """Locate a DXBC container within a single Unity shader program segment."""
    if len(data) < 4 or not 0 <= index < struct.unpack_from("<I", data)[0] <= (len(data) - 4) // 12:
        raise ValueError("Invalid Unity shader subprogram index")
    pos, size, segment = struct.unpack_from("<III", data, 4 + index * 12)
    if segment or pos + size > len(data):
        raise ValueError("Invalid or unsupported Unity subprogram range")
    body = data[pos:pos + size]
    start = body.find(b"DXBC")
    if start < 0 or start + 32 > len(body):
        raise ValueError("Missing D3D program header")
    length = struct.unpack_from("<I", body, start + 24)[0]
    if not 32 <= length <= len(body) - start:
        raise ValueError("Truncated D3D program")
    return body[start:start + length]


def _instructions(code):
    # The system disassembler reads a compiled program without loading a device or drawing.
    if sys.platform != "win32":
        raise ValueError("Unity D3D11 reflection needs Windows and d3dcompiler_47")
    ptr = ctypes.c_void_p
    disassemble = ctypes.WinDLL("d3dcompiler_47.dll", winmode=0x800).D3DDisassemble
    disassemble.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint, ptr, ctypes.POINTER(ptr)]
    disassemble.restype = ctypes.c_long
    blob = ptr()
    if disassemble(code, len(code), 0, None, ctypes.byref(blob)) < 0 or not blob:
        raise ValueError("D3DDisassemble rejected the pixel program")
    methods = ctypes.cast(blob, ctypes.POINTER(ctypes.POINTER(ptr))).contents
    release = ctypes.WINFUNCTYPE(ctypes.c_ulong, ptr)(methods[2])
    try:
        address = ctypes.WINFUNCTYPE(ptr, ptr)(methods[3])(blob)
        length = ctypes.WINFUNCTYPE(ctypes.c_size_t, ptr)(methods[4])(blob)
        return ctypes.string_at(address, length).decode("ascii", errors="replace").splitlines()
    finally:
        release(blob)


def _body(tree, limit):
    from UnityPy.enums import ShaderCompilerPlatform
    from lz4.block import decompress
    platform = tree["platforms"].index(ShaderCompilerPlatform.kShaderCompPlatformD3D11)
    starts, sizes, plain = (tree[k][platform] for k in ("offsets", "compressedLengths", "decompressedLengths"))
    if not len(starts) == len(sizes) == len(plain) == 1 or not 0 < plain[0] <= limit:
        raise ValueError("Expected one bounded D3D11 program segment")
    raw = bytes(tree["compressedBlob"])
    if not 0 <= starts[0] < starts[0] + sizes[0] <= len(raw):
        raise ValueError("Invalid D3D11 program segment")
    body = decompress(raw[starts[0]:starts[0] + sizes[0]], uncompressed_size=plain[0])
    if len(body) != plain[0]:
        raise ValueError("Incomplete Unity shader program")
    return body


def _parameters(tree, body):
    from UnityPy.enums import ShaderGpuProgramType
    from unity_sky_program import frequencies
    allowed = (ShaderGpuProgramType.kShaderGpuProgramDX11PixelSM40, ShaderGpuProgramType.kShaderGpuProgramDX11PixelSM50)
    variants = {}
    for sub in tree["m_ParsedForm"]["m_SubShaders"]:
        for stage in sub["m_Passes"]:
            program = stage["progFragment"]
            params = program["m_CommonParameters"]
            textures, colors = bindings(stage["m_NameIndices"], params)
            if not any(key.endswith("_StarMap") for key in textures.values()):
                continue
            for group in program["m_PlayerSubPrograms"]:
                for row in group:
                    if row["m_GpuProgramType"] in allowed and not row["m_KeywordIndices"]:
                        index = row["m_BlobIndex"]
                        lines = _instructions(fragment(body, index))
                        variants[index] = frequencies(lines, textures, colors)
    if not variants or len({(v["starTiling"], *v["galaxyTiling"]) for v in variants.values()}) != 1:
        raise ValueError("Expected one consistent D3D11 sky response")
    return {"variants": sorted(variants), "parameters": next(iter(variants.values()))}


def inspect_bundle(raw, name, limit, kind="sky"):
    import UnityPy
    env = UnityPy.load(raw)
    matches = [key for key in env.container.keys() if key.casefold() == name.casefold()]
    if kind == "environment" and not matches:
        return None
    if len(matches) != 1:
        raise ValueError("Missing or ambiguous shader program in the Unity asset bundle")
    obj = env.container[matches[0]].deref()
    if obj.type.name != "Shader" or not 0 < obj.byte_size <= limit:
        raise ValueError("Expected a Unity Shader asset")
    tree = obj.read_typetree()
    if tree["m_ParsedForm"]["m_Name"] != name:
        raise ValueError("Mismatched Unity shader declaration")
    if kind == "environment":
        from unity_environment_program import parameters
        info = parameters(tree, _body(tree, limit))
        if not info:
            return None
    elif kind == "sky":
        info = _parameters(tree, _body(tree, limit))
    else:
        raise ValueError("Unsupported Unity shader reflection target")
    return dict(info, fileID=str(obj.path_id), rawSha256=sha256(obj.get_raw_data()).hexdigest(),
                unity=obj.assets_file.unity_version, reader=UnityPy.__version__)


if __name__ == "__main__":
    # Keep the pure Python type-tree reader local to this worker. UnityPyBoost
    # can corrupt CPython 3.11 reference counts while reading nested shader arrays.
    sys.modules["UnityPy.UnityPyBoost"] = None
    limit = int(sys.argv[2])
    payload = sys.stdin.buffer.read(limit + 1)
    if not payload.startswith(b"UnityFS\0") or len(payload) > limit:
        raise ValueError("Invalid UnityFS input")
    print(json.dumps(inspect_bundle(payload, sys.argv[1], limit, *sys.argv[3:])))

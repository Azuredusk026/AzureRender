"""Reflect two representable light/coverage expressions from compiled Unity Shader Graphs."""
from pathlib import Path
import re

from unity_shader_program import inspect_program, literal


# Entries in the standard ordered 4x4 coverage grid, expressed in seventeenths.
_BAYER = (1, 9, 3, 11, 13, 5, 15, 7, 4, 12, 2, 10, 16, 8, 14, 6)
_TOKEN = re.compile(r"l\([^)]*\)|x\d+\[[^]]*\]\.x|[^,\s]+")
_LIGHT = "_MainLightColor"
_SAMPLE = "_MainTex"


def _varyings(lines):
    """Accept direct vertex inputs only. A COLOR or UV modifier needs a different material."""
    inputs, outputs = {}, {}
    for line in lines:
        if line.strip() == "// Output signature:":
            break
        m = re.match(r"\s*//\s+(COLOR|TEXCOORD)\s+0\s+xyzw\s+(\d+)\s+NONE\s+float\b", line)
        if m:
            inputs["v" + m[2]] = m[1]
    for line in lines:
        parts = _TOKEN.findall(line)
        if len(parts) < 2 or parts[0].startswith(("//", "dcl_")):
            continue
        m = re.fullmatch(r"o(\d+)\.([xyzw]+)", parts[1])
        if m:
            key = "v" + m[1]
            outputs.pop(key, None)
            if parts[0] == "mov" and len(parts) == 3 and m[2] == "xyzw" and parts[2].endswith(".xyzw"):
                outputs[key] = inputs.get(parts[2][:-5])
    return outputs


def _read(token, registers, constants, rgb=False):
    if token.startswith("-"):
        return ("neg", _read(token[1:], registers, constants, rgb))
    numbers = literal(token)
    if numbers:
        return numbers[0] if not rgb or len(set(numbers[:3])) == 1 else None
    name, _, mask = token.partition(".")
    if rgb and mask.startswith("xyz"):
        if name.startswith("cb"):
            return constants.get(name)
        return registers.get(name + ".xyz")
    if mask and len(set(mask)) == 1:
        key = name + "." + mask[0]
        return constants.get(key, registers.get(key))
    return None


def _trace(lines, textures, constants, vertex):
    registers, grid, clips = {}, {}, []
    gains = set()
    varyings = _varyings(vertex)
    registers.update({key + ".xyz": "COLOR" for key, value in varyings.items() if value == "COLOR"})
    for line in lines:
        parts = _TOKEN.findall(line)
        if not parts or parts[0].startswith(("//", "dcl_", "ps_")) or parts[0] in ("ret", "\0"):
            continue
        if len(parts) < 2:
            return None
        op, dest, *args = parts
        if op == "discard_nz":
            clips.append(registers.get(dest))
            continue
        slot = re.fullmatch(r"(x\d+)\[(\d+)\]\.x", dest)
        if slot and op == "mov" and len(args) == 1:
            grid.setdefault(slot[1], {})[int(slot[2])] = _read(args[0], registers, constants)
            continue
        reg, _, mask = dest.partition(".")
        if not re.fullmatch(r"[ro]\d+", reg) or not mask:
            return None
        rgb = mask == "xyz"
        values = [_read(arg, registers, constants, rgb or op == "dp3") for arg in args]
        result = None
        if op in ("sample", "sample_b") and len(args) in (3, 4) and mask == "xyzw":
            uv, resource = args[:2]
            if not uv.endswith(".xyxx") or varyings.get(uv[:-5]) != "TEXCOORD" or not resource.endswith(".xyzw"):
                return None
            result = textures.get(resource[:-5])
        elif op == "mov" and len(args) == 1:
            lookup = re.fullmatch(r"(x\d+)\[(r\d+\.[xyzw]) \+ 0\]\.x", args[0])
            if lookup and registers.get(lookup[2]) == "grid-index":
                table = grid.get(lookup[1], {})
                if len(table) == 16 and all(table.get(i) == round(n / 17, 6) for i, n in enumerate(_BAYER)):
                    result = "Bayer"
            else:
                result = values[0]
        elif op == "ishl" and args == [dest, "l(2)"]:
            result = "row-offset"
        elif (op == "and" and mask == "xy" and len(args) == 2 and args[0] == reg + ".xyxx"
              and registers.get(reg + ".x") == "row-offset" and (literal(args[1]) or [])[:2] == [12, 3]):
            result = "grid-address"
        elif (op == "iadd" and values == ["column", "row"] and args[0][:-1] == args[1][:-1]):
            result = "grid-index"
        elif op == "movc" and len(values) == 3 and values[0] == "coverage-toggle":
            # In the non-MSAA branch Unity keeps the unfiltered distance to the cutoff.
            result = values[2]
        elif op == "ne" and len(values) == 2 and args[0].startswith("cb") and values[1] == 0:
            result = "coverage-toggle"
        elif op in ("add", "mul", "mad", "dp3", "rsq", "lt"):
            result = (op, *values)
            if rgb and op == "mul":
                gains.update(v for v in values if isinstance(v, float) and 0 <= v <= 16)
        # Invalidate overlapping writes, even when the operation isn't modelled.
        if any(lane in mask for lane in "xyz"):
            registers.pop(reg + ".xyz", None)
        for lane in mask:
            registers.pop(reg + "." + lane, None)
        if result == "grid-address":
            registers[reg + ".x"], registers[reg + ".y"] = "row", "column"
        elif mask == "xyzw" and op in ("sample", "sample_b"):
            registers[reg + ".xyz"] = result
            registers[reg + ".w"] = ("alpha", result)
        elif rgb or len(mask) == 1:
            registers[dest] = result
    if len(clips) != 1 or not isinstance(clips[0], tuple) or clips[0][::2] != ("lt", 0.):
        return None
    return registers.get("o0.xyz"), clips[0][1], gains


def response(lines, textures, constants, vertex):
    """Match both output expressions. Reject partial matches and unrecognised program variants."""
    if len(lines) > 1024 or len(vertex) > 1024:
        return None
    traced = _trace(lines, textures, constants, vertex)
    if not traced:
        return None
    output, clip, gains = traced
    normal = ("mul", ("rsq", ("dp3", _LIGHT, _LIGHT)), _LIGHT)
    alpha = ("alpha", _SAMPLE)
    if clip == ("mad", alpha, "_Fade", ("neg", ("add", ("neg", "Bayer"), 1.))):
        for gain in gains:
            base = ("mul", _SAMPLE, ("mul", _LIGHT, gain))
            delta = ("mad", ("mul", _SAMPLE, normal), gain, ("neg", base))
            if output == ("mad", "_SunlightScaler", delta, base):
                return {"normalizeLight": "_SunlightScaler", "baseIntensity": gain, "ditherFade": "_Fade"}
    if (isinstance(clip, tuple) and len(clip) == 3 and clip[:2] == ("add", alpha)
            and isinstance(clip[2], float) and -1 <= clip[2] <= 0):
        for base in (("mul", _SAMPLE, "COLOR"), ("mul", "COLOR", _SAMPLE)):
            delta = ("mad", base, normal, ("neg", base))
            lit = ("mad", "_SunColorMultiply", delta, base)
            if output == ("mad", lit, "_Color", "_Emission"):
                return {"lightMix": "_SunColorMultiply", "vertexColor": True, "baseColor": "_Color",
                        "emission": "_Emission", "cutoff": -clip[2]}
    return None


def _variants(program, types):
    return {row["m_BlobIndex"] for group in program["m_PlayerSubPrograms"] for row in group
            if row["m_GpuProgramType"] in types and not row["m_KeywordIndices"]}


def parameters(tree, body):
    """Only publish a response shared by all default forward variants with a main light."""
    from UnityPy.enums import ShaderGpuProgramType as GPU
    from unity_shader_program import _instructions, bindings, fragment

    vertices = (GPU.kShaderGpuProgramDX11VertexSM40, GPU.kShaderGpuProgramDX11VertexSM50)
    pixels = (GPU.kShaderGpuProgramDX11PixelSM40, GPU.kShaderGpuProgramDX11PixelSM50)
    inputs, outputs, answer = set(), set(), None
    for sub in tree["m_ParsedForm"]["m_SubShaders"]:
        for stage in sub["m_Passes"]:
            program = stage["progFragment"]
            tex, cb = bindings(stage["m_NameIndices"], program["m_CommonParameters"], packed=True)
            if _SAMPLE not in tex.values() or _LIGHT not in cb.values():
                continue
            vs = _variants(stage["progVertex"], vertices)
            ps = _variants(program, pixels)
            if len(vs) != 1 or not ps or len(ps) > 16:
                return None
            vertex = _instructions(fragment(body, next(iter(vs))))
            for index in ps:
                result = response(_instructions(fragment(body, index)), tex, cb, vertex)
                if not result or (answer and answer != result):
                    return None
                answer = result
            inputs.update(vs)
            outputs.update(ps)
    if answer:
        return {"variants": sorted(outputs), "vertexVariants": sorted(inputs), "parameters": answer}
    return None


def bundle_source(project):
    return getattr(project, "runtime_config", {}).get("sourceLighting", {}).get("shaderBundle")


def resolve(project, name):
    bundle = bundle_source(project)
    if not bundle:
        return None
    if not isinstance(bundle, str) or Path(bundle).suffix.lower() != ".bundle" or Path(bundle).is_absolute():
        raise ValueError("Expected an Assets-relative Unity shader bundle")
    name = name.removeprefix("RecoveryFallback/")
    cache = getattr(project, "_environment_programs", None)
    if cache is None:
        cache = project._environment_programs = {}
    key = (bundle, name)
    if key not in cache:
        path = project.root / bundle
        info = inspect_program(project.read(path), name, project.max_asset_bytes, "environment")
        cache[key] = dict(info, source=project.relative(path), shader=name) if info and info.get("parameters") else None
    return cache[key]

"""Recognize the distance-only URP light loop declared by a lilToon forward pass."""
from pathlib import Path
import re


def _read(project, path):
    text = project.read(path).decode("utf-8-sig", errors="replace")
    return re.sub(r"//[^\n]*|/\*.*?\*/", " ", text, flags=re.S)


def _forward(project, path):
    """Resolve adjacent Unity shader and exported ShaderLab pass names. Verify the declaration."""
    text = _read(project, path)
    targets = re.findall(r'\bUsePass\s+"([\w./-]+)/FORWARD"', text, re.I)
    if len(targets) > 1:
        return None
    if targets:
        name = targets[0]
        names = {name.replace("/", "_"), name.rsplit("/", 1)[-1]}
        matches = []
        for stem in sorted(names):
            candidate = path.with_name(stem + ".shader")
            if candidate.is_file():
                body = _read(project, candidate)
                if re.match(r'\s*Shader\s*"' + re.escape(name) + '"', body):
                    matches.append((candidate, body))
        if len(matches) != 1:
            return None
        path, text = matches[0]
    blocks = [part for part in re.split(r"\bPass\s*\{", text)[1:]
              if re.search(r'\bName\s*"FORWARD"', part, re.I)]
    if not blocks or not all(re.search(r"(?m)^\s*#pragma\b[^\n]*\b_ADDITIONAL_LIGHTS\b", x) for x in blocks):
        return None
    return path, blocks


def _include(project, path, text, name):
    refs = [Path(ref) for ref in re.findall(r'(?m)^\s*#\s*include\s+"([^"]+)"', text)
            if Path(ref).name == name]
    if len(refs) != 1:
        return None, ""
    ref = refs[0]
    child = (project.root if ref.parts[0] == "Assets" else path.parent) / ref
    if child.resolve().is_relative_to(project.assets) and child.is_file():
        return child, _read(project, child)
    return None, ""


def _loops(text):
    for hit in re.finditer(r"\bvoid\s+lilGetAdditionalLights\s*\([^;{}]*\)\s*\{", text):
        depth = 1
        for brace in re.finditer(r"[{}]", text[hit.end():]):
            depth += 1 if brace[0] == "{" else -1
            if not depth:
                body = text[hit.end():hit.end() + brace.start()]
                if re.search(r"\bGetAdditionalLight\s*\(", body):
                    yield body
                break


def _distance_only(body):
    """Accept only the two-argument lookup and direct distance term for both accumulators."""
    calls = re.findall(r"\bLight\s+(\w+)\s*=\s*GetAdditionalLight\s*\(\s*\w+\s*,\s*\w+\s*\)\s*;", body)
    if (not calls or len(set(calls)) != 1 or len(calls) != len(re.findall(r"\bGetAdditionalLight\s*\(", body))
            or re.search("shadow", body, re.I)):
        return False
    light = calls[0]
    terms = re.findall(r"\b(lightColor|lightDirection)\s*\+=\s*([^;]+);", body)
    if any(sum(name == key for name, _ in terms) != len(calls) for key in ("lightColor", "lightDirection")):
        return False
    for key, term in terms:
        formula = re.sub(r"\s+", "", term)
        color = light + r"\.color\.rgb"
        gain = r"\*" + light + r"\.distanceAttenuation\*strength"
        pattern = color + gain if key == "lightColor" else (
            r"dot\(" + color + r",[^;]+\)" + gain + r"\*" + light + r"\.direction")
        if not re.fullmatch(pattern, formula):
            return False
    return True


def additional_lights(project, shader):
    cache = getattr(project, "_toon_lighting", None)
    if cache is None:
        cache = project._toon_lighting = {}
    path = project.root / shader["source"]
    if path not in cache:
        cache[path] = _analyze(project, path)
    return cache[path]


def _analyze(project, path):
    resolved = _forward(project, path)
    if not resolved:
        return None
    forward, blocks = resolved
    results = [_response(project, forward, text) for text in blocks]
    return results[0] if all(row == results[0] for row in results) else None


def _response(project, forward, body):
    _, pipeline = _include(project, forward, body, "lil_pipeline_urp.hlsl")
    if not re.search(r"(?m)^\s*#\s*define\s+LIL_URP\b", pipeline):
        return None
    common, text = _include(project, forward, body, "lil_common.hlsl")
    if not common:
        return None
    library, source = _include(project, common, text, "lil_common_macro.hlsl")
    loops = list(_loops(source))
    if len(loops) == 1 and _distance_only(loops[0]):
        return {"pass": project.relative(forward), "source": project.relative(library),
                "function": "lilGetAdditionalLights", "receiveLocalShadows": False}
    return None

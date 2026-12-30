"""Trace UV multiply factors to named atmosphere samples in an optional Unity shader bundle."""
from pathlib import Path
import json
import math
import re
import subprocess
import sys


def _lanes(token):
    match = re.fullmatch(r"(r\d+)(?:\.([xyzw]+))?", token)
    return [(match[1], c) for c in (match[2] or "xyzw")] if match else []


def _literal(token):
    if token.startswith("l(") and token.endswith(")"):
        try:
            values = list(map(float, token[2:-1].split(",")))
        except ValueError:
            return None
        if len(values) in (1, 4):
            return values * 4 if len(values) == 1 else values
    return None


def frequencies(lines, textures, colors):
    """Follow individual vector lanes. Unrelated noise samples do not define a galaxy frequency."""
    scales, samples = {}, {}
    results = [set() for _ in range(4)]
    for line in lines:
        parts = re.findall(r"l\([^)]*\)|[^,\s]+", line.strip())
        if len(parts) < 2 or parts[0].startswith(("//", "dcl_")):
            continue
        op, dest, *args = parts
        lanes = _lanes(dest)
        if not lanes:
            continue
        factors = None
        sample = None
        if op in ("mul", "mad") and len(args) >= 2:
            a, b = args[:2]
            if a.startswith(("r", "v")):
                factors = _literal(b)
            elif b.startswith(("r", "v")):
                factors = _literal(a)
            for const, value in ((a, b), (b, a)):
                name = colors.get(const.partition(".")[0], "")
                tint = re.search(r"_GalaxyColor([123])$", name)
                if tint:
                    for src in _lanes(value):
                        if src in samples:
                            results[int(tint[1])].add(samples[src])
        if op in ("sample", "sample_l") and len(args) >= 3:
            uv = _lanes(args[0])[:2]
            name = textures.get(args[1].partition(".")[0], "")
            if len(uv) == 2 and uv[0] in scales and scales[uv[0]] == scales.get(uv[1]):
                if name.endswith("_StarMap"):
                    results[0].add(scales[uv[0]])
                if name.endswith("_GalaxyVariationMap"):
                    sample = scales[uv[0]]
        for lane in lanes:
            scales.pop(lane, None)
            samples.pop(lane, None)
            if factors:
                scales[lane] = factors["xyzw".index(lane[1])]
            if sample is not None:
                samples[lane] = sample
    if any(len(row) != 1 for row in results):
        raise ValueError("Incomplete or ambiguous sky texture frequencies")
    values = [next(iter(row)) for row in results]
    if not all(math.isfinite(x) and .01 <= x <= 64 for x in values):
        raise ValueError("Invalid sky texture frequencies")
    return {"starTiling": values[0], "galaxyTiling": values[1:]}


def inspect_program(raw, name, limit):
    worker = Path(__file__).with_name("unity_shader_program.py")
    result = subprocess.run([sys.executable, "-B", str(worker), name, str(limit)],
                            input=raw, capture_output=True, timeout=30)
    if result.returncode:
        raise ValueError("Failed to read Unity sky program: " + result.stderr.decode(errors="replace")[-640:])
    return json.loads(result.stdout)


class SkyPrograms:
    def __init__(self, project, bundle=None):
        self.project = project
        self.bundle = bundle
        self.entries = {}

    def resolve(self, declaration):
        if not self.bundle:
            return None
        name = declaration.removeprefix("RecoveryFallback/")
        if name not in self.entries:
            path = self.project.root / self.bundle
            if path.suffix.lower() != ".bundle" or Path(self.bundle).is_absolute():
                raise ValueError("Expected an Assets-relative Unity shader bundle")
            raw = self.project.read(path)
            info = inspect_program(raw, name, self.project.max_asset_bytes)
            self.entries[name] = dict(info, source=self.project.relative(path), shader=name)
        return self.entries[name]

"""Validate imported probe layers, priorities and parallax with the native Vulkan query."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(project, build, work_dir):
    if os.environ.get("AZURE_DISPATCH_SERIAL") != "1":
        raise RuntimeError("Run this GPU check via the shared dispatcher")
    assets = project / "assets"
    binding = json.loads((assets / "scene.azurelevel").read_text(encoding="utf-8"))["reflectionProbe"]
    if binding["version"] != 4 or not binding["texture"].startswith("assets:/"):
        raise ValueError("Expected the local version-four calibration field")
    texture = (assets / binding["texture"][8:]).resolve()
    if not texture.is_relative_to(assets.resolve()):
        raise ValueError("Calibration array escaped the generated project")
    queries = [(-1, 1, 0), (-1, 0, -1), (.25, 0, 1), (1, 1, 0), (2.25, 1, 0), (4, 1, 0)]
    expected = [[0, 1, 0, 0], [1, 0, 0, 0], [0, .5, .5, 0], [0, 0, 1, 0], [0, 0, .5, .5], [0, 0, 0, 1]]
    data = np.asarray([[x, 0, 0, 0, dx, dy, 0, 1, 0, 1, 0, 0] for x, dx, dy in queries], dtype="<f4")
    with tempfile.TemporaryDirectory(dir=work_dir) as tmp:
        folder = Path(tmp)
        metadata, samples = folder / "field.json", folder / "queries.bin"
        data.tofile(samples)
        exe = "AzureReflectionProbeFieldGpuTests" + (".exe" if os.name == "nt" else "")
        for shifted in (True, False):
            if not shifted:
                binding["field"]["probes"][0].pop("captureOffset")
                expected[0] = [1, 0, 0, 0]
            metadata.write_text(json.dumps(binding["field"]), encoding="ascii")
            output = subprocess.check_output(
                [build / exe, build / "shaders/probes/reflection_probe_field_test.comp.spv", texture,
                 metadata, samples], text=True, timeout=60)
            result = [list(map(float, row.split())) for row in output.splitlines() if len(row.split()) == 4
                      and row[0] in "-+.0123456789"]
            np.testing.assert_allclose(result, expected, atol=.015)
            print(f"captureOffset={shifted} field samples={result}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("project", "build", "work_dir"):
        parser.add_argument(name, type=Path)
    check(**vars(parser.parse_args()))

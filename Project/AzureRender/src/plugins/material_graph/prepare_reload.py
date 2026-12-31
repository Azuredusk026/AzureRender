"""Prepare the project-local shader reload profile used by Material Graph."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import tempfile

BASELINE = "// Azure Material Graph 1\n"
ANCHOR = "vec4 normalFlags = materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[22];"
MESH = re.compile(r"mesh(_object)?(_bindless)?(_samples)?(_clipmap)?(_field)?(_early)?(_shared)?(_lighting)?\.frag\.spv")


def prepare(project, catalog):
    project = project.resolve(strict=True)
    catalog = catalog.resolve(strict=True)
    data = json.loads(catalog.read_text(encoding="utf-8"))
    if project.suffix != ".azureproject" or data["schemaVersion"] != 2:
        raise ValueError("Expected an Azure project and shader catalog v2")
    root = (catalog.parent/data["sourceRoot"]).resolve(strict=True)
    shaders = (catalog.parent/data["binaryRoot"]).resolve(strict=True)
    compiler = (catalog.parent/data["compiler"]).resolve(strict=True)
    programs = [p for p in data["programs"] if p["source"] == "mesh.frag" and MESH.fullmatch(p["output"])]
    if not programs or not all((shaders/p["output"]).is_file() for p in programs):
        raise ValueError("Build the renderer before preparing graph previews")
    # Derive a private source tree. Never modify the shared build or native sources.
    files = {p.relative_to(root): p.read_bytes() for p in sorted(root.rglob("*"))
             if p.is_file() and p.suffix in (".glsl", ".h")}
    mesh = (root/"mesh.frag").read_text(encoding="utf-8")
    if mesh.count(ANCHOR) != 1:
        raise ValueError("Unknown mesh fragment interface")
    files[Path("mesh.frag")] = mesh.replace(ANCHOR, ANCHOR+'\n#include "graph_inputs.glsl"').encode()
    files[Path("graph_inputs.glsl")] = BASELINE.encode()
    identity = hashlib.sha256()
    for name, content in files.items():
        identity.update(name.as_posix().encode()+b"\0"+content)
    work = project.parent/".azure/material-graph"
    if work.resolve() != work:
        raise ValueError("Expected a local project cache")
    work.mkdir(parents=True, exist_ok=True)
    source = work/("sources-"+identity.hexdigest()[:16])
    if not source.exists():
        with tempfile.TemporaryDirectory(dir=work) as stage:
            folder = Path(stage)/"source"
            for name, content in files.items():
                (folder/name).parent.mkdir(parents=True, exist_ok=True)
                (folder/name).write_bytes(content)
            folder.rename(source)
    if source.resolve() != source or (source/"graph_inputs.glsl").read_bytes() != BASELINE.encode():
        raise ValueError("Graph preview cache is in use or has been changed")
    profile = dict(schemaVersion=2, maximumPrograms=len(programs), completeCatalog=False,
                   pollIntervalMs=250, sourceRoot=source.name, scratchRoot="candidates",
                   compiler=compiler.as_posix(), binaryRoot=shaders.as_posix(), programs=programs)
    config = work/"reload.json"
    with tempfile.NamedTemporaryFile(mode="w", dir=work, delete=False, encoding="utf-8") as temp:
        json.dump(profile, temp, indent=2)
    Path(temp.name).replace(config)
    return config


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--catalog", type=Path, default=Path("build/ninja-msvc-release/shader-reload.json"))
    args = parser.parse_args()
    print(prepare(args.project, args.catalog))

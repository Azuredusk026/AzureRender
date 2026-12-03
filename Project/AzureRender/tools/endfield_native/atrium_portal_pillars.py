"""Read captured portal geometry for the historical route verifier."""

from pathlib import Path


SOURCE_FILE = Path("structure/native-acc193b8d13ad487.glb")
WORLD_ORIGIN = [0.07227283716201782, 1.061997652053833, 37.1617546081543]
WORLD_YAW = 5.008955668017734e-06


def captured_geometry(path):
    """Read the source primitive and its verified world placement."""
    import numpy as np
    from endfield_native.mesh_uv import _read
    from retarget_animation import read_glb

    document, chunks = read_glb(path)
    mesh, = document["meshes"]
    primitive, = mesh["primitives"]
    binary, = [data for kind, data in chunks if kind == 0x004e4942]
    if primitive.get("mode", 4) != 4:
        raise ValueError("Expected a triangle mesh for the atrium portal pillars")
    positions = _read(document, binary, primitive["attributes"]["POSITION"], "VEC3", (5126,))
    indices = _read(document, binary, primitive["indices"], "SCALAR", (5123, 5125)).reshape(-1, 3)
    if len(indices) != 2549:
        raise ValueError("Unexpected atrium portal structural triangle count")
    angle = np.radians(WORLD_YAW)
    sine, cosine = np.sin(angle), np.cos(angle)
    basis = np.array([[cosine, 0, -sine], [0, 1, 0], [-sine, 0, -cosine]])
    return positions, indices, positions @ basis.T + WORLD_ORIGIN

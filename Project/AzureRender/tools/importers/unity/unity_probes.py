"""Convert source SH and authored Unity tetrahedra to the engine's sampled volume."""
import struct
from hashlib import sha256

import numpy as np

from unity_mesh import position
from unity_probe_hull import INFINITE, extend_grid


def tetrahedral_grid(coords, coefficients, indices_by_cell):
    origin = coords.min(axis=0)
    spans = coords.max(axis=0) - origin
    intervals = min(64, max(4, 2 * int(np.ceil(np.cbrt(len(coords))))))
    spacing = float(max(spans)) / intervals
    if spacing <= 0:
        raise ValueError("Coincident light probes cannot define a grid")
    dims = np.ceil(spans / spacing - 1e-9).astype(int) + 1
    cells = np.zeros((int(np.prod(dims)), 27))
    valid = np.zeros(len(cells), dtype=bool)
    finite_count = 0
    for indices in indices_by_cell:
        # The outer cells are handled separately by extend_grid.
        if indices[3] in INFINITE:
            continue
        if min(indices) < 0 or max(indices) >= len(coords):
            raise ValueError("Light probe tetrahedron references a missing position")
        corners = coords[indices]
        basis = corners[1:] - corners[0]
        try:
            inverse = np.linalg.inv(basis)
        except np.linalg.LinAlgError:
            continue
        finite_count += 1
        lo = np.maximum(0, np.ceil((corners.min(axis=0)-origin)/spacing - 1e-8).astype(int))
        hi = np.minimum(dims-1, np.floor((corners.max(axis=0)-origin)/spacing + 1e-8).astype(int))
        if np.any(lo > hi):
            continue
        xyz = np.indices(hi-lo+1).reshape(3,-1).T + lo
        offsets = xyz[:,0] + dims[0]*(xyz[:,1] + dims[1]*xyz[:,2])
        free = ~valid[offsets]
        offsets = offsets[free]
        bary = (origin + xyz[free]*spacing - corners[0]) @ inverse
        weights = np.column_stack((1-bary.sum(axis=1), bary))
        inside = np.all(weights >= -1e-8, axis=1)
        cells[offsets[inside]] = weights[inside] @ coefficients[indices]
        valid[offsets[inside]] = True
    if not valid.any():
        raise ValueError("No grid point lies in a finite light probe tetrahedron")
    metadata = {"method": "tetrahedral", "sourceTetrahedra": len(indices_by_cell),
                "finiteTetrahedra": finite_count, "validCells": int(valid.sum())}
    return origin, spacing, dims, cells, valid, metadata


def irradiance(compiler, obj):
    data = obj.data
    probe_data = data.get("m_Data", data.get("m_LightProbes", data))
    positions = probe_data.get("m_Positions", [])
    harmonics = data.get("m_BakedCoefficients", [])
    if not positions or len(positions) != len(harmonics):
        compiler.project.warning(obj, "m_BakedCoefficients", "missing-baked-positions-or-SH")
        return None, {}
    coords = np.array([position(p) for p in positions])
    values = []
    for row in harmonics:
        terms = row if isinstance(row, list) else [row.get(f"sh[{i}]", row.get(f"sh[{i:2}]")) for i in range(27)]
        if len(terms) != 27 or any(v is None for v in terms):
            raise ValueError("Expected 27 Unity light probe coefficients")
        values.append(terms)
    coefficients = np.asarray(values, dtype=float)
    if not np.isfinite(coords).all() or not np.isfinite(coefficients).all():
        raise ValueError("Nonfinite light probe position or SH")
    axes = [np.unique(axis) for axis in coords.T]
    gaps = np.concatenate([np.diff(axis) for axis in axes])
    dims = [len(a) for a in axes]
    regular = (np.prod(dims) == len(coords) == len(np.unique(coords, axis=0))
               and (not len(gaps) or np.allclose(gaps, gaps[0])))
    topology = probe_data.get("m_Tetrahedralization") or {}
    rays = topology.get("m_HullRays")
    tetrahedra = [] if regular and not rays else (topology.get("m_Tetrahedra") or [])
    if not regular and not tetrahedra:
        compiler.project.warning(obj, "m_Positions", "irregular-probe-grid-requires-source-tetrahedra")
        return None, {}
    indices = np.array([[int(t[f"indices[{i}]"]) for i in range(4)] for t in tetrahedra], dtype=np.int64)
    if regular:
        origin = coords.min(axis=0)
        spacing = gaps[0] if len(gaps) else 1
        cells = coefficients[np.lexsort((coords[:, 0], coords[:, 1], coords[:, 2]))]
        metadata = {"method": "regular", "validCells": len(cells)}
        grid = origin, spacing, np.asarray(dims), cells, np.ones(len(cells)), metadata
    else:
        grid = tetrahedral_grid(coords, coefficients, indices)
    if rays:
        grid = extend_grid(coords, coefficients, indices, rays, grid)
    origin, spacing, dims, cells, valid, metadata = grid
    metadata.update(sourceProbes=len(coords), dimensions=list(map(int,dims)), spacing=float(spacing))
    rgb = cells.reshape(-1,3,9)
    packed = np.zeros((len(cells),32),dtype="<f4")
    for channel in range(3):
        a = rgb[:,channel,:]
        packed[:,channel*8:channel*8+8] = np.column_stack(
            (a[:,3],a[:,1],-a[:,2],a[:,0]-a[:,6],a[:,4],-a[:,5],3*a[:,6],-a[:,7]))
    packed[:,24:27] = rgb[:,:,8]
    packed[:,27] = valid
    payload = b"AZIV0002" + struct.pack("<4f3I", *origin, spacing, *dims) + packed.tobytes()
    name = "irradiance-" + sha256(payload).hexdigest()[:20] + ".aziv"
    (compiler.output/name).write_bytes(payload)
    return {"version": 2, "asset":"assets:/"+name,"enabled":True,"intensity":1}, metadata

"""Recover the native stereographic lens from an authored sky shell and its parent transforms."""
from math import atan2, degrees

import numpy as np

from unity_environment import transform_matrix
from unity_mesh import vertex_arrays
from unity_source import external, local


def _projection(points, texcoords, basis):
    """Recover uv = center + (a + ib) * (x + iz) / (1 + y) at the pole and horizon."""
    positions = points @ basis.T
    lengths = np.linalg.norm(positions, axis=1)
    if not np.all(np.isfinite(lengths)) or np.any(lengths <= 0):
        return None
    # Use the authored rim, independent of the small tilt of a parent. Compute
    # the projected directions in world space, including nonuniform scales.
    height = points[:, 1] * np.linalg.norm(basis[:, 1]) / lengths
    upper = height >= 0
    rays = positions[upper] / lengths[upper, None]
    # Require coverage of the pole, the rim and both horizontal axes. A
    # cropped quad or a partial ring cannot identify a complete sky lens.
    if (len(rays) < 5 or rays[:, 1].max() < .8 or rays[:, 1].min() > .25
            or np.any(np.ptp(rays[:, [0, 2]], axis=0) < 1)):
        return None
    rim = abs(height) <= abs(height).min() + np.finfo(np.float16).eps / 2
    if rim.sum() < 4 or rays[:, 1].min() <= -.5:
        return None
    direction = (positions[:, 0] + 1j * positions[:, 2]) / np.maximum(lengths * .5, lengths + positions[:, 1])
    texture = texcoords[:, 0] + 1j * texcoords[:, 1]
    center = texture[height.argmax()]
    axis = direction[rim]
    if np.any(abs(axis) < .5) or np.any(np.ptp(np.stack((axis.real, axis.imag)), axis=1) < 1):
        return None
    coefficient = ((texture[rim] - center) / axis).mean()
    radius = abs(coefficient)
    error = abs(texture[upper | rim] - (center + coefficient * direction[upper | rim]))
    rms = np.sqrt(np.mean(error ** 2))
    # Allow tessellation and half precision UVs. Reject reflection, angular
    # maps and non-spherical deformations beyond the native lens model.
    if (not 0 < radius <= 2 or not 0 <= center.real <= 1 or not 0 <= center.imag <= 1
            or rms > .05 * radius or error.max() > .1 * radius):
        return None
    return {"samples": len(error), "rimSamples": int(rim.sum()), "rmsUvError": float(rms), "maxUvError": float(error.max()),
            "parameters": {"domeRadius": float(radius), "domeCenter": [float(center.real), float(center.imag)],
                           "domeRotationDegrees": degrees(atan2(coefficient.imag, coefficient.real))}}


def read_dome(compiler, renderer):
    """Read a static MeshFilter. Preserve angular sampling for unsupported projections."""
    owner = local(renderer.data.get("m_GameObject"))
    if owner == "0" or renderer.kind != "MeshRenderer":
        return None
    filters = compiler.components.get(owner, {}).get("MeshFilter", [])
    if not filters:
        return None
    if len(filters) != 1:
        raise ValueError("Ambiguous atmosphere MeshFilter")
    ref = filters[0].data.get("m_Mesh")
    if local(ref) == "0":
        return None
    project = compiler.project
    mesh = external(project, ref, "Mesh") if ref.get("guid") else compiler.docs.get(local(ref))
    if not mesh or mesh.kind != "Mesh":
        raise ValueError("Missing atmosphere Mesh")
    if not mesh.data.get("m_VertexData", {}).get("m_VertexCount"):
        project.warning(mesh, "m_VertexData", "unsupported-sky-projection")
        return None
    arrays = vertex_arrays(mesh.data, lambda key, reason: project.warning(mesh, key, reason))
    lens = None
    if "TEXCOORD_0" in arrays:
        # Translation follows the camera and has no effect on a direction.
        basis = transform_matrix(compiler, compiler.owners[owner])[:3, :3]
        lens = _projection(arrays["POSITION"], arrays["TEXCOORD_0"], basis)
    if lens is None:
        project.warning(mesh, "TEXCOORD_0", "unsupported-sky-projection")
        return None
    return dict(lens, source=project.relative(mesh.path), fileID=mesh.source_id)

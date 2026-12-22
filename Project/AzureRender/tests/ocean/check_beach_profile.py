"""Check the world-space shore chart against the generated triangle bed."""
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "projects/OceanCoast"))
import generate as coast
import rock_surface as rocks


def verify_chart(profile):
    angle = np.deg2rad(profile["landwardDegrees"])
    nx, nz = np.cos(angle), np.sin(angle)
    u = np.linspace(-32., 50., 321)[:, None]
    q = np.linspace(-6., 4., 401)[None, :]
    x, z = nz*u + nx*q, -nx*u + nz*q
    d = coast.shore_distance(x, z, profile)
    # Moving one metre along a normal must change the signed distance by
    # one metre. This keeps the wet boundary single-valued on every section.
    if not np.allclose(np.diff(d, axis=1), np.diff(q, axis=1), atol=1e-6):
        raise ValueError("The shoreline folds back into the dry region")


def check_bed():
    profile = coast.PROFILE
    verify_chart(profile)
    verify_chart(dict(profile, landwardDegrees=-24., shorelineOffsetMeters=-1.2,
                      primaryBend=[0., 5., 0.], secondaryBend=[0., 1., 0.]))
    vertices, normals, _, faces = coast.terrain()
    triangles = vertices[faces]
    center = triangles.mean(axis=1)
    d = coast.shore_distance(center[:, 0], center[:, 2])
    check = (np.abs(d) <= profile["runupMeters"]) & (center[:, 0] < 20.)
    bed = profile["beachGrade"] * d[check]
    relief = center[check, 1] - bed
    # Compare against the minimum geometric envelope used by ocean_swash.glsl.
    clearance = .032 - relief
    if not np.isfinite(clearance).all() or clearance.min() <= 0:
        raise ValueError("The swash envelope intersects the beach relief")
    if np.min(normals[faces[check], 1]) < .90:
        raise ValueError("Steep face in the sand runout")
    return dict(checkedTriangles=int(check.sum()), minimumClearance=float(clearance.min()),
                maximumRelief=float(np.max(np.abs(relief))), chartCases=2)


def check_rocks():
    count = vertices = triangles = 0
    for variant, rock in coast.outcrops(rocks.make_rock):
        p, n, uv, faces = rocks.geometry(rock, variant)
        if faces.min() < 0 or faces.max() >= len(p) or len(n) != len(p) or len(uv) != len(p):
            raise ValueError("Invalid rock index or attribute count")
        if not np.isfinite(uv).all() or not np.isfinite(p).all() or not np.allclose(np.linalg.norm(n, axis=1), 1.):
            raise ValueError("Invalid rock coordinates or normals")
        a, b, c = p[faces].transpose(1, 0, 2)
        cross = np.cross(b - a, c - a)
        if (np.sum(cross[:, None, :] * n[faces], axis=2) <= 0).any():
            raise ValueError("Degenerate or back-facing weathered triangle")
        _, weld = rocks.topology(rocks.resolution(rock))
        _, first = np.unique(weld, return_index=True)
        if not np.allclose(p, p[first[weld]]) or not np.allclose(n, n[first[weld]]):
            raise ValueError("Separated rock chart boundaries")
        count += 1
        vertices += len(p)
        triangles += len(faces)
    if not count:
        raise ValueError("No weathered outcrops")
    return dict(count=count, vertices=vertices, triangles=triangles)


if __name__ == "__main__":
    print(json.dumps(dict(**check_bed(), rocks=check_rocks()), indent=2))

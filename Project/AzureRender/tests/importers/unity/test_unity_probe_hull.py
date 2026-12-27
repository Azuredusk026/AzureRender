"""Inspect the native irradiance volume emitted for two public lighting variants."""
from collections import Counter
import itertools
import math
import struct
import tempfile
import unittest

import numpy as np

from test_unity_import import read
from test_unity_rigs import write_unity
from test_unity_scenarios import ScenarioFixture


class HullFixture(ScenarioFixture):
    def __init__(self, root):
        super().__init__(root)
        points = [(-1, -1, 1), (1, -1, -1), (-1, 1, -1), (1, 1, 1)]
        rays = [dict(zip("xyz", (v/math.sqrt(3) for v in p))) for p in points]
        faces = [(*f, -1 if i % 2 else -2) for i, f in enumerate(itertools.combinations(range(4), 3))]
        tetra = [{f"indices[{k}]": j for k, j in enumerate(row)} for row in [(0, 1, 2, 3), *faces]]
        self.topology = {"m_HullRays": rays, "m_Tetrahedra": tetra}
        self.probes = {"m_Positions": [dict(zip("xyz", p)) for p in points],
                       "m_Tetrahedralization": self.topology}
        for i, variant in enumerate(self.variants):
            lights = [{"coefficients": [c + .3*i] + [0]*26} for c in (.05, .3, .6, .9)]
            variant["sceneLightingData"]["lightProbes"] = lights
        self.probes["m_BakedCoefficients"] = [[.1]+[0]*26 for _ in points]

    def compile(self, **options):
        write_unity(self.assets/"Radiance.asset", (258, 25800000, "LightProbes", self.probes))
        return super().compile(**options)


def volume(project, variant):
    level = read(project/"assets"/variant["level"].removeprefix("assets:/"))
    entry = level["irradianceVolume"]
    data = (project/"assets"/entry["asset"].removeprefix("assets:/")).read_bytes()
    if data[:8] != b"AZIV0002":
        raise ValueError("Expected quadratic irradiance")
    x, y, z, step, w, h, d = struct.unpack_from("<4f3I", data, 8)
    cells = np.frombuffer(data, dtype="<f4", offset=36).reshape(d, h, w, 32)

    def sample(point):
        fx, fy, fz = (np.asarray(point) - [x, y, z])/step
        if not (0 <= fx < w and 0 <= fy < h and 0 <= fz < d):
            return np.zeros(32)
        return cells[round(fz), round(fy), round(fx)]

    return sample


class ProbeHullTests(unittest.TestCase):
    def test_scenarios_use_their_own_harmonics_beyond_the_boundary_face(self):
        with tempfile.TemporaryDirectory() as tmp:
            project, report = HullFixture(tmp).compile()
            for i, variant in enumerate(report["lightmapScenarios"][0]["variants"]):
                sample = volume(project, variant)
                # The three vertices of x+y+z=1 contribute equally along this ray.
                np.testing.assert_allclose(sample((.5, .5, .5))[[3, 27]], [.6+.3*i, 1], atol=1e-6)

    def test_regular_grid_retains_its_corner_and_fades_hull_harmonics(self):
        with tempfile.TemporaryDirectory() as tmp:
            fixture = ScenarioFixture(tmp)
            points = [tuple(1 if i & bit else -1 for bit in (1, 2, 4)) for i in range(8)]
            finite = [(0, x, x+y, 7) for x, y, _ in itertools.permutations((1, 2, 4))]
            counts = Counter(f for t in finite for f in itertools.combinations(t, 3))
            faces = [(*f, 0xffffffff) for f, n in counts.items() if n == 1]
            sh = []
            for x, y, z in points:
                row = [0.]*27
                row[0], row[11], row[26] = .5+.3*x+.03*y-.06*z, z, x+y
                sh.append(row)
            topology = {
                "m_HullRays": [dict(zip("xyz", (v/math.sqrt(3) for v in p))) for p in points],
                "m_Tetrahedra": [{f"indices[{i}]": n for i, n in enumerate(t)} for t in finite+faces],
            }
            data = {"m_Positions": [dict(zip("xyz", p)) for p in points],
                    "m_BakedCoefficients": sh, "m_Tetrahedralization": topology}
            write_unity(fixture.assets/"Radiance.asset", (258, 25800000, "LightProbes", data))
            for variant in fixture.variants:
                variant["sceneLightingData"]["lightProbes"] = [{"coefficients": v} for v in sh]
            project, report = fixture.compile()
            variant = report["lightmapScenarios"][0]["variants"][0]
            sample = volume(project, variant)
            np.testing.assert_allclose(sample((1, -1, -1))[[3, 10, 26, 27]], [.71, -1, 0, 1], atol=1e-6)
            # A radial ray reaches (3,-1,-1) from (1,-1/3,-1/3), sqrt(11)/3 steps away.
            np.testing.assert_allclose(sample((3, -1, -1))[[3, 10, 26, 27]],
                                       [.77, -1/3, 2/3, 2-math.sqrt(11)/3], atol=1e-6)
            self.assertEqual(variant["sampling"]["hullFaces"], 12)
            self.assertEqual(variant["sampling"]["interiorCells"], 8)

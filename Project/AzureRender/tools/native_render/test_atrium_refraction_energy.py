import unittest

import numpy as np

from .atrium_refraction_energy import BYTECODE, decompose, verify_energy, verify_probe_binding


class ProbeEnergyTests(unittest.TestCase):
    def terms(self, weight=1):
        d = np.array([.02, .03, .06])
        radiance = np.array([1., 2., 3.])
        response = np.array([.03, .04, .05])
        indirect = radiance * response
        specular = np.array([.1, .05, .04])
        background = np.array([.008, .014, .018])
        resolved = specular*(1-weight)+background*weight
        return [d, radiance, response, indirect, d+indirect, specular, background, weight,
                resolved, d+indirect+resolved]

    def test_full_and_partial_background_preserve_probe(self):
        for weight in (0., .375, 1.):
            report = verify_energy(*self.terms(weight))
            self.assertGreater(report["environment"], .05)
            self.assertLess(report["maxError"], 1e-12)
            self.assertAlmostEqual(report["totalBeforeFog"],
                                   report["diffuse"] + report["environment"]
                                   + report["directSpecular"]*(1-weight) + report["transmission"]*weight)

    def test_reject_misattribution_even_when_total_matches(self):
        for i in (0, 1, 2, 3, 4, 5, 6, 8, 9):
            parts = self.terms(.5)
            parts[i][1] += .005
            with self.subTest(component=i), self.assertRaises(ValueError):
                verify_energy(*parts)
        with self.assertRaises(ValueError):
            verify_energy(*self.terms(1.1))
        parts = self.terms()
        parts[1][1] = np.nan
        with self.assertRaises(ValueError):
            verify_energy(*parts)

    def test_only_verified_program_and_single_array(self):
        srv = [{"location": {"slot": 3}, "descriptor": {"resource": "ResourceId::14742"}}]
        stage = {"bytecode_sha256": BYTECODE, "bindings": {"srv": srv}}
        verify_probe_binding(stage)
        with self.assertRaises(ValueError):
            verify_probe_binding(dict(stage, bytecode_sha256="other"))
        srv.extend(srv)
        with self.assertRaises(ValueError):
            verify_probe_binding(stage)
        srv.pop()
        srv[0]["descriptor"]["resource"] = "ResourceId::0"
        with self.assertRaises(ValueError):
            verify_probe_binding(stage)

    def test_unverified_probe_path(self):
        with self.assertRaises(ValueError):
            decompose([], .271)
        init = {"r19": [0., 0., 4., 0.]}
        with self.assertRaises(ValueError):
            decompose([(415, init), (416, {}), (427, {})], .271)
        init["r19"][2] = 2.
        with self.assertRaises(ValueError):
            decompose([(415, init), (416, {}), (427, {}), (469, {})], .271)

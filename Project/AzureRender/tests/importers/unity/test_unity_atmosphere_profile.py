"""Sample Unity weather assets separately from the saved scene preview."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


def rgb(r, g, b):
    return dict(r=r, g=g, b=b)


def gradient():
    return {"mode": "0", "gradientVal": {
        "m_Mode": "0", "m_NumColorKeys": "3", "m_NumAlphaKeys": "2",
        "ctime0": "100", "ctime1": "30100", "ctime2": "63100", "ctime3": "63100",
        "key0": rgb(0, 1, 0), "key1": rgb(4, 0, 1), "key2": rgb(1, 0, 0), "key3": rgb(0, 0, 0)}}


class AtmosphereProfileTests(unittest.TestCase):
    def sample(self, fields, day=.5, effects=()):
        from unity_atmosphere_profile import sample_profile
        return sample_profile(fields, day, effects)

    def test_hdr_gradient_uses_only_live_keys_and_clamps_ends(self):
        profile = {"cloudColor": gradient()}
        before = deepcopy(profile)
        self.assertEqual(self.sample(profile, 0)["cloudColor"], rgb(0, 1, 0))
        self.assertEqual(self.sample(profile, 1)["cloudColor"], rgb(1, 0, 0))
        value = self.sample(profile, 15100 / 65535)["cloudColor"]
        self.assertEqual(value, rgb(2, .5, .5))
        self.assertEqual(profile, before)

    def test_fog_evaluates_independent_alpha_and_color_keys_at_the_selected_time(self):
        field = gradient()
        curve = field["gradientVal"]
        curve.update(atime0=5100, atime1=45100)
        curve["key0"]["a"], curve["key1"]["a"] = .2, 1
        data = {"fogColor3": field, "fogStart2": {"value": "13.25", "overrideValue": 1},
                "fogColor1": {"mode": 1, "colorVal": dict(r=3, g=.4, b=.2, a=.25)},
                "cloudDetailAmount": {"mode": 1, "floatVal": "37"},
                "galaxy2Color": {"mode": 1, "colorVal": rgb(2, 1, 3)}}
        out = self.sample(data, 15100 / 65535)
        self.assertEqual(out["fogColor3"], dict(r=2, g=.5, b=.5, a=.4))
        self.assertEqual(out["fogColor1"], dict(r=3, g=.4, b=.2, a=.25))
        self.assertEqual(out["fogStart2"], 13.25)
        self.assertEqual(out["cloudDetailAmount"], 37.)
        self.assertEqual(out["galaxy2Color"], rgb(2, 1, 3))
        self.assertEqual(self.sample(data, 0)["fogColor3"]["a"], .2)
        self.assertEqual(self.sample(data, 1)["fogColor3"]["a"], 1)
        for field_name, value in (("atime1", 5100), ("m_NumAlphaKeys", 0), ("atime0", -1)):
            with self.subTest(field=field_name), self.assertRaises(ValueError):
                self.sample({"fogColor5": {"mode": 0, "gradientVal": dict(curve, **{field_name: value})}})
        curve["key0"]["a"] = 1.01
        with self.assertRaisesRegex(ValueError, "alpha"):
            self.sample(data)

    def test_constant_color_and_unweighted_curve_preserve_hdr_and_tangents(self):
        profile = {"starColor": {"mode": 1, "colorVal": rgb(".25", 0, 12)},
                   "cloudCohesion": {"mode": 1, "floatVal": ".45"},
                   "galaxyIntensity": {"mode": 0, "curveVal": {"m_Curve": [
                       dict(time=0, value=0, inSlope=0, outSlope=2),
                       dict(time=1, value=1, inSlope=0, outSlope=0)]}}}
        self.assertEqual(self.sample(profile), {"starColor": rgb(.25, 0, 12),
                                                "cloudCohesion": .45, "galaxyIntensity": .75})

    def test_storm_filter_changes_ambient_after_sampling_without_tinting_the_cloud_twice(self):
        parameters = {"mode": 1, "colorVal": rgb(.8, .4, 0)}
        profile = dict(ambientLightZenithColor=parameters, cloudColor=parameters, skyZenithColor=parameters)
        effects = [{"overrides": {"filterSaturation": "-1", "filterValue": "-.3"}},
                   {"overrides": {"cloudFilter": rgb(.1, .4, .6), "filterColor": rgb(1, .5, .25)}}]
        sky = self.sample(profile, effects=effects)
        self.assertEqual(sky["ambientLightZenithColor"], rgb(.5, .25, .125))
        self.assertEqual(sky["cloudColor"], rgb(.8, .4, 0))
        self.assertEqual(sky["skyZenithColor"], rgb(.8, .4, 0))

    def test_inactive_storage_does_not_shadow_authored_constants(self):
        fields = {"sunPitch": {"mode": 1, "floatVal": "-30", "curveVal": {}},
                  "ambientLightMultiplier": {"mode": "1", "floatVal": "2.5"},
                  "unknown": {"mode": 1}}
        self.assertEqual(self.sample(fields), dict(ambientLightMultiplier=2.5, sunPitch=-30))
        self.assertEqual(self.sample({}), {})

    def test_bad_gradient_keys_and_active_nonfinite_values_fail_before_emission(self):
        for name, value in [("ctime1", 99), ("ctime0", -1), ("ctime2", 65536),
                            ("m_NumColorKeys", 9), ("key0", rgb(1, 0, "nan"))]:
            with self.subTest(name=name), self.assertRaises(ValueError):
                field = gradient()
                field["gradientVal"][name] = value
                self.sample({"cloudColor": field})
        for bad in [{"mode": 2}, {"mode": 1, "floatVal": "inf"}]:
            with self.assertRaises(ValueError):
                self.sample({"galaxyIntensity": bad})
        for time in (-.1, float("nan"), 1.1):
            with self.assertRaises(ValueError):
                self.sample({}, time)

    def test_weather_selection_uses_profile_time_while_solar_direction_uses_physical_time(self):
        from types import SimpleNamespace as Obj
        from unity_source_atmosphere import Atmospheres

        profile = {"ambientLightMultiplier": dict(mode=1, floatVal=1.5),
                   "skyHorizonColor": gradient(),
                   "cloudColor": dict(mode=1, colorVal=rgb(.8, .8, .4))}
        project = Obj(root=Path("/asset"), objects=lambda p: {"20": Obj(data=profile)})
        sphere = Obj(kind="MonoBehaviour", source_id="14", data=dict(
            m_GameObject={"fileID": 21}, timeModule={"fileID": 22}, usePhysicalSunHeight="1",
            skyZenithColor=rgb(.1, .2, .3), skyHorizonColor=rgb(.5, .6, .7),
            ambientLightMultiplier=4, ambientLightHorizonColor=rgb(.2, .3, .2),
            cloudColor=rgb(1, 1, 1), cloudHighlightColor=rgb(2, 3, 1),
            highAltitudeCloudColor=rgb(.2, 1, .5), sunDirection=45))
        clock = Obj(kind="MonoBehaviour", source_id="22", data=dict(modifiedDayPercentage=0, currentTime=1))
        compiler = Obj(docs={"14": sphere, "22": clock}, owners={"21": "25"}, project=project)
        service = Atmospheres(Obj(compiler=compiler, roots={"25": "spring"}, ancestry=lambda tr: [tr]), {})
        service.weather["spring"] = dict(atmosphere={"source": "sky.asset", "fileID": "20"},
                                         effects=[dict(overrides={"cloudFilter": rgb(.5, 1, .25)})])
        actual, record = service.select("Spring", {})
        self.assertEqual(actual["horizonColor"], [0, 1, 0])
        self.assertEqual(actual["intensity"], 1.5)
        self.assertEqual(record["sampled"]["cloudColor"], rgb(.8, .8, .4))
        self.assertEqual(actual["cloudColor"], [.4, .8, .1])
        sphere.data["usePhysicalSunHeight"] = "0"
        normal, _ = service.select("Spring", {})
        self.assertEqual(normal["horizonColor"], [1, 0, 0])
        self.assertEqual(actual["cloudLightDirection"], normal["cloudLightDirection"])
        self.assertEqual(sphere.data["ambientLightMultiplier"], 4)
        self.assertNotIn("sampled", service.weather["spring"])
        clock.data.pop("currentTime")
        fallback, audit = service.select("Spring", {})
        self.assertEqual(fallback["horizonColor"], [.5, .6, .7])
        self.assertNotIn("sampled", audit)


if __name__ == "__main__":
    unittest.main()

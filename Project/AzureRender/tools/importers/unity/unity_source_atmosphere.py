"""Derive a native sky from the selected Unity atmosphere, weather FX and baked ambient light."""
from __future__ import annotations

from math import cos, isfinite, radians, sin, tau

from unity_animation import interpolate, keys
from unity_atmosphere_maps import AtmosphereMaps
from unity_atmosphere_profile import sample_profile
from unity_master import enum_members
from unity_mesh import vector
from unity_sky_material import apply_material
from unity_source import external, local
from unity_window_views import cloud_lighting


def _number(value):
    x = float(value)
    if not isfinite(x):
        raise ValueError("Non-finite atmosphere control")
    return x


def _rgb(value):
    result = vector(value, "rgb")
    if len(result) != 3 or any(not isfinite(v) or v < 0 for v in result):
        raise ValueError("Invalid atmosphere color")
    return result


def _ambient(color, multiplier):
    factor = max(1., *color)
    return {"color": [v / factor for v in color], "intensity": _number(multiplier) * factor}


def _solar_ray(atmosphere, day):
    """Parent yaw and roll, then a local daily pitch. Convert the forward ray to native -Z."""
    yaw = radians(_number(atmosphere["sunDirection"]))
    roll = radians(_number(atmosphere.get("sunPitch", 0)))
    pitch = tau * (day - .25)
    x, y, z = sin(roll) * sin(pitch), -cos(roll) * sin(pitch), cos(pitch)
    return [cos(yaw) * x + sin(yaw) * z, y, sin(yaw) * x - cos(yaw) * z]


def _weather(compiler, service, enumeration):
    """Resolve serialized enum keys by their C# declaration. Never assume list order."""
    project = compiler.project
    members = enum_members(project.read(project.root / enumeration).decode("utf-8-sig"),
                           enumeration.rsplit("/", 1)[-1].split(".")[0])
    result = {}
    for table, kind, keys in (("_weatherProfiles", "weather", ("WeatherProf",)),
                              ("_atmosphereProfiles", "atmosphere", ("AtmosphereProf", "AtomosphereProf"))):
        for row in service.data.get(table, []):
            name = members[int(row["WeatherType"])].casefold()
            entry = result.setdefault(name, {})
            if kind in entry:
                raise ValueError("Repeated Unity weather key " + name)
            src = next((row[x] for x in keys if x in row), None)
            profile = external(project, src, "MonoBehaviour")
            entry[kind] = {"source": project.relative(profile.path), "fileID": profile.source_id}
            if kind == "weather":
                entry["effects"] = []
                for ref in profile.data.get("FX", []):
                    if local(ref) == "0":
                        continue
                    obj = external(project, ref, "MonoBehaviour")
                    overrides = {k: v["value"] for k, v in obj.data.items() if isinstance(v, dict)
                                 and int(v.get("overrideValue", 0)) and "value" in v}
                    for key in ("filterColor", "filterValue", "filterSaturation", "cloudFilter", "sunFilter"):
                        if key in obj.data:
                            overrides[key] = obj.data[key]
                    entry["effects"].append({"source": project.relative(obj.path), "fileID": obj.source_id,
                                             "overrides": overrides})
    return result


def _compose_fog(project, atmosphere, weather, effects):
    """Resolve one settled COZY weather state. Never add FX to a transient scene snapshot."""
    reference = weather.get("defaultClouds")
    steps = []
    if local(reference) != "0":
        clouds = external(project, reference, "MonoBehaviour")
        origin = {"source": project.relative(clouds.path), "fileID": clouds.source_id}
        setting = clouds.data.get("fogDensity")
        if not isinstance(setting, dict) or "value" not in setting:
            raise ValueError("Missing fogDensity.value in " + origin["source"])
        base = density = _number(setting["value"])
        for fx in effects:
            if "fogDensity" not in fx["overrides"]:
                continue
            obj = project.objects(project.root / fx["source"])[fx["fileID"]]
            curve = obj.data.get("transitionTimeModifier")
            if not isinstance(curve, dict) or not curve.get("m_Curve"):
                raise ValueError("Missing transitionTimeModifier in " + fx["source"])
            weight = _number(interpolate(keys(curve, 1), 1.)[1])
            value = _number(fx["overrides"]["fogDensity"])
            density = max(0., min(5., _number(density + value * weight)))
            steps.append(dict(source=fx["source"], fileID=fx["fileID"], value=value, curveWeight=weight,
                              after=density))
    elif "fogDensity" in weather or "fogDensity" in atmosphere:
        origin = None
        base = density = _number(weather.get("fogDensity", atmosphere.get("fogDensity")))
    else:
        return None
    multiplier = _number(atmosphere.get("fogDensityMultiplier", 1.))
    return dict(defaultClouds=origin, base=base, contributions=steps, multiplier=multiplier,
                intensity=density, density=density * multiplier)


class Atmospheres:
    def __init__(self, lights, spec):
        self.sources, self.mobile, self.weather = {}, set(), {}
        compiler = lights.compiler
        self.images = AtmosphereMaps(compiler)
        self.docs = compiler.docs
        self.project = compiler.project
        for obj in self.docs.values():
            if obj.kind != "MonoBehaviour":
                continue
            if {"skyZenithColor", "skyHorizonColor"} <= obj.data.keys():
                tr = compiler.owners.get(local(obj.data.get("m_GameObject")))
                if tr is None:
                    continue
                for node in lights.ancestry(tr):
                    if node in lights.roots:
                        name = lights.roots[node]
                        if name in self.sources:
                            raise ValueError("Ambiguous atmosphere for " + name)
                        self.sources[name] = obj
                        break
            if "_weatherProfiles" in obj.data and "_atmosphereProfiles" in obj.data:
                if "weatherEnum" in spec:
                    if self.weather:
                        raise ValueError("Ambiguous weather profile owner")
                    self.weather = _weather(compiler, obj, spec["weatherEnum"])
                for key, ref in obj.data.items():
                    if key.startswith("_mobile") and key.endswith("Sky") and local(ref) != "0":
                        self.mobile.add(compiler.owners[local(ref)])
        if "weatherEnum" in spec and not self.weather:
            raise ValueError("No matching weather profile owner")

    def select(self, name, environment):
        source = self.sources.get(name.casefold())
        if not source:
            self.images.resolve({}, {})
            if "skyColor" not in environment:
                raise ValueError("No Unity sky or baked ambient color for " + name)
            return (_ambient(_rgb(environment["skyColor"]), environment.get("intensityMultiplier", 1)),
                    {"source": "environmentSettings"})
        q = source.data
        atmosphere = self.weather.get(name.casefold(), {})
        weather = self.docs.get(local(q.get("weatherModule")))
        time = self.docs.get(local(q.get("timeModule")))
        params = weather.data if weather else {}
        profile = {}
        if "atmosphere" in atmosphere:
            reference = atmosphere["atmosphere"]
            profile = self.project.objects(self.project.root / reference["source"])[reference["fileID"]].data
            physical = int(q.get("usePhysicalSunHeight", 1))
            key = "modifiedDayPercentage" if physical else "currentTime"
            day = time.data.get(key) if time else q.get("sunAngle")
            if day is not None:
                sampled = sample_profile(profile, day, atmosphere.get("effects", ()))
                atmosphere = dict(atmosphere, sampleTime=_number(day), sampled=sampled)
                q = {**q, **sampled}
        ambient = q.get("ambientLightZenithColor", environment.get("skyColor", q["skyHorizonColor"]))
        sky = _ambient(_rgb(ambient), q.get("ambientLightMultiplier", environment.get("intensityMultiplier", 1)))
        sky.update(zenithColor=_rgb(q["skyZenithColor"]), horizonColor=_rgb(q["skyHorizonColor"]), gradientMix=1.)
        images = self.images.resolve(q, profile)
        if images:
            effects = atmosphere.get("effects", ())
            fog = _compose_fog(self.project, q, params, effects)
            if fog is not None:
                images["fogComposition"] = fog
            apply_material(sky, q, params, effects, images)
        stars = _rgb(q["starColor"]) if "starColor" in q else [0.] * 3
        sky["starIntensity"] = min(8., max(stars))
        sky["starClustering"] = min(1., _number(q.get("galaxyIntensity", 0)))
        coverage = _number(params.get("cumulus", 0))
        for effect in atmosphere.get("effects", []):
            if "cumulusCoverage" in effect["overrides"]:
                coverage = _number(effect["overrides"]["cumulusCoverage"])
        height = _number(params.get("borderHeight", q.get("borderHeight", 0)))
        border = _number(params.get("borderEffect", q.get("borderEffect", 0)))
        variation = _number(params.get("borderVariation", q.get("borderVariation", 0)))
        sky["cloudCoverage"] = min(1., coverage)
        if height > 0:
            sky.update(cloudBankHeight=height, cloudBankVariation=variation, cloudBankOpacity=border)
        if "cloudCohesion" in q:
            sky["cloudDepth"] = _number(q["cloudCohesion"])
        fields = ("cloudColor", "cloudHighlightColor", "highAltitudeCloudColor")
        clouds = {key: _rgb(q[key]) for key in fields if key in q}
        controls = cloud_lighting(q, sky["intensity"])
        if controls:
            tint = q.get("cloudFilter")
            for effect in atmosphere.get("effects", []):
                tint = effect["overrides"].get("cloudFilter", tint)
            if tint is not None and not images:
                factors = _rgb(tint)
                for key in fields:
                    controls[key] = [v * scale for v, scale in zip(clouds[key], factors, strict=True)]
            sky.update(controls)
        record = dict(atmosphere, **images, fileID=source.source_id, stars=stars, clouds=clouds, cumulus=coverage,
                      borderHeight=height, borderEffect=border, borderVariation=variation)
        solar_time = time.data.get("modifiedDayPercentage") if time else q.get("sunAngle")
        if solar_time is not None:
            record["time"] = {"fileID": time.source_id if time else source.source_id, "day": _number(solar_time)}
            if "sunDirection" in q and controls:
                sky["cloudLightDirection"] = _solar_ray(q, record["time"]["day"])
        if weather:
            record["weatherModule"] = weather.source_id
        return sky, record

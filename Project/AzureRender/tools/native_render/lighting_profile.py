"""Publish a separate runtime, window and material profile for a lighting comparison."""
import argparse
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "importers/unity"))
try:
    from unity_material_profiles import load_profiles
    from unity_scenarios import scenario_lighting
    from unity_window_views import sky_parameters
finally:
    sys.path.pop(0)


def unique(items):
    result = {}
    for key, value in items:
        if not isinstance(key, str) or not key or key in result:
            raise ValueError(f"Invalid or repeated profile key {key!r}")
        result[key] = value
    return result


def record(value, field):
    if not isinstance(value, dict):
        raise ValueError(f"Expected an object at {field}")
    return value


def sibling(base, name):
    if not isinstance(name, str) or Path(name).name != name or not name.endswith(".json"):
        raise ValueError("Expected a local JSON file name")
    path = (base / name).resolve()
    if path.parent != base:
        raise ValueError("Profile path escaped the source folder")
    return path


def lighting(runtime, presets):
    table = runtime["lightingScenarios"]
    if presets.keys() - table.keys():
        raise ValueError("Unknown lighting preset")
    for name, patch in presets.items():
        source = table[name]
        for key, value in record(patch, name).items():
            if key == "interiorLights":
                if not isinstance(value, list):
                    raise ValueError("Expected an interior light array")
                target = unique((light["id"], light) for light in source.get(key, []))
                changes = unique((light["id"], light) for light in value)
                if changes.keys() - target.keys():
                    raise ValueError("Unknown interior light")
                for id_, change in changes.items():
                    target[id_].update(change)
            elif key in ("mainLight", "characterFill", "sky", "renderSettings"):
                if key == "sky" and "replaceNodes" in record(value, key):
                    raise ValueError("Lighting profiles cannot rebind nodes")
                source.setdefault(key, {}).update(record(value, key))
            elif key == "irradianceIntensity":
                source[key] = value
            else:
                raise ValueError(f"Unknown lighting section {key}")
        # Some legacy source adapters skip unknown light properties. Reject
        # anything that would silently disappear after publication.
        native = scenario_lighting(SimpleNamespace(runtime_config=runtime), name)
        expected = dict(source)
        if "interiorLights" in source:
            expected["interiorLights"] = [{"enabled": True, **item} for item in source["interiorLights"]]
        if any(native.get(key) != value for key, value in expected.items()):
            raise ValueError(f"Lossy lighting conversion for {name}")


def apply(runtime, windows, materials, preset):
    if preset.keys() - {"schemaVersion", "lightingScenarios", "skyViews", "materials"}:
        raise ValueError("Only lighting, window sky and material fields are accepted")
    lighting(runtime, record(preset.get("lightingScenarios", {}), "lightingScenarios"))
    views = unique((row["name"], row) for row in windows["entries"])
    changes = record(preset.get("skyViews", {}), "skyViews")
    if changes.keys() - views.keys():
        raise ValueError("Unknown sky view")
    for key, sky in changes.items():
        row = views[key]
        row.setdefault("sky", {}).update(sky_parameters(sky, key))
        sky_parameters(row["sky"], key)
    classes = record(preset.get("materials", {}), "materials")
    if classes.keys() - {r["class"] for r in materials["rules"]}:
        raise ValueError("Missing material class in source rules")
    for rule in materials["rules"]:
        details = record(classes.get(rule["class"], {}), rule["class"])
        if details.keys() - {"angelRing", "hair", "softShadow", "radianceScale", "styleParameters"}:
            raise ValueError("Only material lighting values can be overridden")
        for key, value in details.items():
            if key in ("hair", "angelRing", "softShadow"):
                rule.setdefault(key, {}).update(deepcopy(record(value, key)))
            else:
                rule[key] = deepcopy(value)


def publish(source, preset, output):
    source, preset, output = map(Path, (source, preset, output))
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    source, preset = source.resolve(strict=True), preset.resolve(strict=True)
    inputs = {}

    def read(path):
        raw = path.read_bytes()
        value = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique)
        version = record(value, path.name).get("schemaVersion")
        if type(version) is not int or version != 1:
            raise ValueError(f"Expected schemaVersion 1: {path.name}")
        inputs[path] = sha256(raw).hexdigest()
        return value

    try:
        runtime = read(source)
        sky = sibling(source.parent, runtime["uiPresentation"]["scenery"]["profile"])
        material = sibling(source.parent, runtime["materialProfiles"])
        if len({source, sky, material, preset}) != 4:
            raise ValueError("Expected distinct profile files")
        windows, materials = read(sky), read(material)
        apply(runtime, windows, materials, read(preset))
        documents = {source.name: runtime, sky.name: windows, material.name: materials}
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError(f"Incomplete lighting profile: {error}") from error

    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temp:
        target = Path(temp) / "publish"
        target.mkdir()
        for name, doc in documents.items():
            data = json.dumps(doc, allow_nan=False, ensure_ascii=False, indent=2)
            (target / name).write_bytes((data + "\n").encode("utf-8"))
        load_profiles(target / material.name)
        if any(sha256(path.read_bytes()).hexdigest() != digest for path, digest in inputs.items()):
            raise ValueError("A source profile changed during publication")
        target.rename(output)
    return output / source.name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source", "preset", "output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    try:
        print(publish(args.source, args.preset, args.output))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()

"""Include selected transparent emitters in the scene's projected reflection source."""
import argparse
import copy
import hashlib
import json
from pathlib import Path

from .atrium_lighting_profile import digest, read, require
from .atrium_sign_probe import _json

GROUPS = {
    "bands": (10285, 10302, 10383, 10398, 10415),
    "glyphs": (10480, 10975),
    "shaft": (9160, 10875),
    "strands": (10337, 10350, 10450, 10463, 10497),
    "lifts": (10510, 10596, 10609),
    "markers": (10527, 10544, 10698, 10715),
    "upper": (10842, 10366, 10127, 10251),
}
INPUTS = {
    9160: ("captured-fog/event-9160.gltf",
            "558125560837ad81c34295fb02ed90387dbbffa832e9630b8de869f44a53e9c8"),
    10127: ("captured-vfx-vertex-color/event-10127-0.gltf",
            "3691b7a36087be980a451c654a226724fc0d9faecb381ef2ca21ecbc27abd239"),
    10251: ("captured-glyph/event-10251.gltf",
            "b83f4c0457003cf6ebe56363ec5924db36829603fb117ff4afc6097e4fcd749e"),
    10285: ("captured-distortion/event-10285.gltf",
            "7f1603de6fd8868c1b40aad460a844d7cdc703c2e5f4c136860f3f6e7cc53374"),
    10302: ("captured-distortion/event-10302.gltf",
            "7aa460351e36acc91fb7d4a57bb6849bc4957d409b6070ad99587b202c502550"),
    10337: ("captured-vfx-vertex-color/event-10337-0.gltf",
            "b8d476b9ca51778cdd1af5d6ab65c5f188fd7848cf00b17be58ca9aa41a731a2"),
    10350: ("captured-vfx-vertex-color/event-10350-0.gltf",
            "e1d3d99e01e8681654ef71e97887a4cb9010d967857ac65126f993751e4fb1dc"),
    10366: ("captured-vfx-vertex-color/event-10366-0.gltf",
            "12177adc9d789a10bfaf39f1429a0c2147a51d6c0d698d118b61035b23daa45f"),
    10383: ("captured-distortion/event-10383.gltf",
            "d4887f5c1da7055b7b3ee98edb9d3bb9ec6f6ba87e9c7e58085920dcade3a674"),
    10398: ("captured-distortion/event-10398.gltf",
            "786f5ba971588de5eecaf8f0e87eae577081d40c58467455e2c0b3a0309d0c7c"),
    10415: ("captured-distortion/event-10415.gltf",
            "62bbd238f51d938579770640c411ad70bd2b254bdd94a4a3e69435997978ddbf"),
    10450: ("captured-vfx-vertex-color/event-10450-0.gltf",
            "c8608fd70cee51516e2ff8d34a180b6cc91ff14e5ff3985c34315f8e1000ef6a"),
    10463: ("captured-vfx-vertex-color/event-10463-0.gltf",
            "79a3bd32f6c9ebea652f11352f39db0b1782ebbadbae57fb50d05bf08500cf62"),
    10480: ("captured-central-glyph/event-10480.gltf",
            "df488d21a694ab8663a5ba090680cedd1cfdafd22e07a244f5eda78b1eb6610a"),
    10497: ("captured-vfx-vertex-color/event-10497-0.gltf",
            "c8c0285d586d8b836ba0defb759ebb6b74107a7899bff7ab3994b215da26130e"),
    10510: ("captured-vfx-vertex-color/event-10510-0.gltf",
            "b9aaf958bc19dd6438f437b1b39c430c93d5e3e3256e1e7e78569da183f61d86"),
    10527: ("captured-vfx-vertex-color/event-10527-0.gltf",
            "adc7d53918f463c2b0c279dfb5f2d3a259b1b7a68ee1b8269f9ee474475da6dc"),
    10544: ("captured-vfx-vertex-color/event-10544-0.gltf",
            "a4d7943247c6b101836a88f472cc9c3219252cf12fd4d6cb87e1b4f5eb0a8e46"),
    10596: ("captured-vfx-vertex-color/event-10596-0.gltf",
            "953d08f287d48c96199563e9e7077667654a0805f3277d70c88b176adf49c0c2"),
    10609: ("captured-vfx-vertex-color/event-10609-0.gltf",
            "f643b69924f124a647849b10349bfb8fa855679e922870f8128317e163b77b9f"),
    10698: ("captured-vfx-vertex-color/event-10698-0.gltf",
            "479de76552e57c4491562ba1496ad66ad632a74a14864f2166137fb23ea00517"),
    10715: ("captured-vfx-vertex-color/event-10715-0.gltf",
            "ce4047ccb60a13028157e0e18b4ea95d4c7fc1dd8a2a253ab837ca25cb32cc8e"),
    10842: ("captured-vfx-vertex-color/event-10842-0.gltf",
            "d944adf8bc223c7e7eef98fa5c4219099ba63d014ae6d56f996eb88e102d5b46"),
    10875: ("captured-fog/event-10875.gltf",
            "c5eff125f3fc8036a4b3e5b106d7ab9d831dceed60fa6464dc37780d61b4f117"),
    10975: ("captured-late-glyph/event-10975.gltf",
            "f5b59cae90fc54b01b5b20bba492441b44cf0dc856809028adf552abb57e665b"),
}


def bind(source):
    """Use the original geometry, depth, animation, color and blend in both views."""
    doc = copy.deepcopy(source)
    material, = doc["materials"]
    require(material.get("alphaMode") == "BLEND", "Expected a translucent surface")
    surface = material["extras"]["azureRenderMaterial"]["surface"]
    require(surface.get("lighting") == "unlit" and surface.get("composite", "alpha") == "alpha"
            and "submission" not in surface, "Unexpected alpha radiance pass")
    require(doc["meshes"] and all(m["primitives"] and all(p.get("material", 0) == 0 for p in m["primitives"])
                                  for m in doc["meshes"]), "Expected a single material binding")
    surface["submission"] = "projected-reflection"
    return (json.dumps(doc, indent=2, ensure_ascii=False, allow_nan=False)+"\n").encode("utf8")


def assemble(project, groups):
    require(groups and all(g in GROUPS for g in groups) and len(set(groups)) == len(groups),
            "Expected distinct supported layers")
    outputs, inputs = {}, {}
    for group in groups:
        for event in GROUPS[group]:
            path, expected = INPUTS[event]
            require(path not in outputs and digest(project/path) == expected,
                    "Unexpected transparent emitter input")
            outputs[path] = bind(read(project/path))
            inputs[str(event)] = dict(group=group, path=path, source=expected,
                                      output=hashlib.sha256(outputs[path]).hexdigest())
    return outputs, dict(schemaVersion=1, events=inputs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("groups", nargs="+", choices=sorted(GROUPS))
    args = parser.parse_args()
    outputs, receipt = assemble(args.project, args.groups)
    args.output.mkdir(parents=True, exist_ok=False)
    for key, data in outputs.items():
        target = args.output/key
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    (args.output/"receipt.json").write_bytes(_json(receipt))


if __name__ == "__main__":
    main()

"""Join local Room decoration rules, models and the scene's changing renderers."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re

from .reference_inventory import META_GUID, digest
from .room_desk_book import local_input
from .room_language import FIELDS, ui_strings
from .room_parity_audit import checked, load, require
from .skinned_mesh_export import UnityScene
from .unlock_catalog import item_rules


SCENE = "Assets/App/Scenes/RoomScene.unity"
CATALOG_PIN = "0c76fdf7931cb796fb3028a231973c89aa5238e20e837c12b197296e98f135a0"
SCRIPTS = "Assets/Scripts/Assembly-CSharp/"
MASTERS = "Assets/App/BulbulAssets/MasterData/ScriptableObjects/"
TABLE = MASTERS + "DecorationMaster.asset"
UNLOCK = MASTERS + "Generated/UnlockDecorationMaster.asset"
PINNED = {
    SCENE: "e2dc043e56623a9eff379dac530c2290d4ce4677cf82a9fea539d5aa306053e8",
    TABLE: "9d2beabca442be7c73201a08eeaaa547659b3c40e3c7323675d8e7191f869597",
    UNLOCK: "04665c4cfbbd5a6db5cf928080725661b9fcc3ed44fc69d39ca9ec0a60bbdeae",
    SCRIPTS + "DecorationService.cs": "343cef9d62a4fea40c2861f11794cd1b6d3ed80cd79e759f404900d60f671c64",
    SCRIPTS + "DecorationsData.cs": "90695e363c50cd9c192e287425c2dcbd3792c045a7c6feade8633e1f239ae55e",
    SCRIPTS + "Bulbul/UnlockConditionService.cs": "8f69cc97f6852543b67155cf0e54cbf1d7eefab30a65696f721408f40319c428",
    "source-lock/story-inventory.json": "20021f5f8e2087916b99ce98cac00ec5ae408faf9c4283db74b27e42e72d6381",
    "source-lock/unlock-catalog.json": "326bb0be2016dbf1a3d8ba7f3e2b81c1de39c2e96a6762ae08da3121dca3afea",
    "source-lock/reference-inventory.json": "f1a6e28bcc0a59144e9461af5e9e034e6c1f2226e16c3b4d2784c760620578a0",
}
CHANGERS = {
    "Active": "a5edfb2f3fee1e3cade411f8dae50e4a633b8ec4ae9b5edb9cab3bcf47f5563e",
    "Common": "7e204517d58c464bbf01a78139e625700db1b98d300f0dc8ab51fa892a797ea8",
    "Glasses": "c1b45388f5d07b368a2de7bb47d5e9c7d09df6499617977022ed150935b12fd1",
    "Headphone": "2637db85ce7ce347f9f792310955888ba0a1fb4d775eb5ec523057110123d409",
    "MatTexture": "ffcf7324d8f11be6c98ec27410f3241e98b9d8cc64c579c45693f20de657d911",
}
PINNED.update({SCRIPTS + "Bulbul/DecorationModelChanger" + kind + ".cs": pin
               for kind, pin in CHANGERS.items()})
ASSET_KINDS = {"Mesh": (4300000, ".asset"), "LensMesh": (4300000, ".asset"),
               "MainTex": (2800000, ".png"), "EmissionTex": (2800000, ".png"),
               "Thumbnail": (21300000, ".asset"), "Icon": (2800000, ".png"),
               "Material": (2100000, ".mat")}


def unique(rows, key):
    result = {}
    for row in rows:
        require(row[key] not in result, f"Duplicate decoration {key}")
        result[row[key]] = row
    return result


def constants(service, name):
    _, found, tail = service.partition("enum Decoration" + name + "Type")
    pairs = re.findall(r"\b(\w+)\s*=\s*(\d+)", tail.partition("}")[0])
    result = {int(n): label for label, n in pairs}
    require(found and pairs and len(pairs) == len(result) == len(set(result.values())), "Ambiguous decoration IDs")
    return result


def keyed_value(data, name, index):
    row = unique(data[name]["m_list"], "Key").get(index)
    return row["Value"] if row else None


def object_id(scene, value, kinds):
    index = value["fileID"]
    require(set(value) == {"fileID"} and index in scene.documents and scene.documents[index][0] in kinds,
            "Decoration object has the wrong component type")
    return index


def bind(data, scene, kind, model, skin):
    """Return exact targets. Optional active objects only apply to their own model or skin."""
    def obj(value, *kinds):
        return object_id(scene, value, kinds)

    if kind == "Active":
        targets = [obj(ref, 1) for field, key in (("_modelObjs", model), ("_skinObjs", skin))
                   for ref in (keyed_value(data, field, key) or [])]
        require(len(targets) == len(set(targets)), "Duplicate active decoration object")
        return (dict(objects=targets), {}) if targets else None
    if kind == "MatTexture":
        return {}, dict(Material=data["_material"], MainTex=keyed_value(data, "_skinTextures", skin))
    if kind == "Common":
        filters = [obj(v, 33) for v in data["_meshFilters"]]
        renderers = [obj(v, 23) for v in data["_meshRenderers"]]
        require(filters and len(filters) == len(renderers)
                and all(scene.read(a)["m_GameObject"] == scene.read(b)["m_GameObject"]
                        for a, b in zip(filters, renderers)), "Decoration renderer and mesh filter disagree")
        targets = dict(meshFilters=filters, renderers=renderers)
    elif kind == "Headphone":
        choice = keyed_value(data, "_modelDatas", model)
        require(choice is not None, "Missing headphone model")
        targets = dict(objects=[obj(choice["ModelObj"], 1)], renderers=[obj(choice["Renderer"], 23, 137)])
    else:
        require(kind == "Glasses", "Unknown decoration controller")
        targets = dict(root=obj(data["_modelRootObj"], 1), sunglasses=obj(data["_sunglasses"], 114))
        if model in (3999, 3004):
            return dict(targets, mode="hidden" if model == 3999 else "sunglasses"), {}
        targets.update(mode="glasses", meshFilters=[obj(data["_frameMeshFilter"], 33),
                                                   obj(data["_lensMeshFilter"], 33)],
                       renderers=[obj(data["_frameMeshRenderer"], 23)])
    inputs = keyed_value(data, "_skinDatas", skin)
    require(inputs is not None and set(inputs) == {
        "Common": {"Mesh", "Material", "MainTex", "EmissionTex"},
        "Glasses": {"Mesh", "LensMesh", "Material", "MainTex"},
        "Headphone": {"Material", "MainTex"}}[kind], "Incomplete decoration appearance")
    return targets, inputs


def resolve_input(source, files, records, slot, reference):
    if slot == "EmissionTex" and reference == {"fileID": 0}:
        return None
    identifier, extension = ASSET_KINDS[slot]
    require(reference and reference.get("fileID") == identifier and reference.get("guid") in files,
            "Missing decoration resource: " + slot)
    guid = reference["guid"]
    path = files[guid]
    require(Path(path).suffix.lower() == extension, "Unexpected decoration asset type")
    if guid not in records:
        asset = local_input(source, path)
        metadata = local_input(source, path + ".meta").read_text(encoding="utf-8-sig")
        require(META_GUID.findall(metadata) == [guid], "Decoration metadata has changed")
        records[guid] = dict(path=path, sha256=digest(asset), bytes=asset.stat().st_size)
    return guid


def controllers(scene, identifiers):
    result = {}
    for index, (kind, start, end) in scene.documents.items():
        if kind != 114 or not any(scene.serialized.find(guid, start, end) >= 0 for guid in identifiers):
            continue
        data = scene.read(index)
        handler = identifiers.get(data["m_Script"].get("guid"))
        if not handler:
            continue
        category = {"Glasses": 3, "Headphone": 2}.get(handler, data.get("_categoryType"))
        require(category in range(1, 13) and data["m_Enabled"] == 1, "Inactive decoration controller")
        result[index] = category, handler, data
    return result


def icon(source, files, records, entry):
    colors = []
    for field in ("IconColor1", "IconColor2"):
        channels = [entry[field][channel] for channel in "rgba"]
        require(all(0 <= value <= 1 for value in channels), "Invalid decoration swatch")
        colors.append("".join(f"{round(value * 255):02x}" for value in channels))
    if entry["Thumbnail"] == {"fileID": 0}:
        return dict(colors=colors)
    guid = resolve_input(source, files, records, "Thumbnail", entry["Thumbnail"])
    sprite = UnityScene(source / records[guid]["path"]).read(21300000)
    texture = resolve_input(source, files, records, "Icon", sprite["m_RD"]["texture"])
    rect = sprite["m_Rect"]
    content = sprite["m_RD"]["textureRect"]
    require(rect["x"] == rect["y"] == 0 and not sprite["m_SpriteAtlas"]["fileID"]
            and all(0 <= content[axis] < content[axis] + content[extent] <= rect[extent]
                    for axis, extent in (("x", "width"), ("y", "height"))),
            "Decoration icon requires atlas coordinates")
    with (source / records[texture]["path"]).open("rb") as stream:
        signature = stream.read(24)
    size = [int.from_bytes(signature[i:i+4], "big") for i in (16, 20)]
    require(signature[:8] == b"\x89PNG\r\n\x1a\n" and size == [rect["width"], rect["height"]],
            "Decoration icon and source dimensions differ")
    return dict(colors=colors, sprite=guid, texture=texture, size=size,
                bounds=[content[k] for k in ("x", "y", "width", "height")])


def appearance(scene, bindings, source, by_guid, records, category, model, skin):
    targets = []
    baseline = None
    for index, (group, kind, component) in bindings.items():
        if category != group:
            continue
        selected = bind(component, scene, kind, model, skin)
        if not selected:
            continue
        parts, inputs = selected
        resources = {name: resolve_input(source, by_guid, records, name, ref)
                     for name, ref in inputs.items()}
        if kind == "Common":
            require(baseline is None or resources == baseline, "Inconsistent appearance across attachment points")
            baseline = resources
        targets.append(dict(changer=index, kind=kind, **parts, resources=resources))
    require(targets, "No source target for a decoration")
    return targets


def assemble(source, dev):
    paths = {name: local_input(dev if name.startswith("source-lock/") else source, name) for name in PINNED}
    for name, path in paths.items():
        checked(path, PINNED[name])
    master = UnityScene(paths[TABLE]).read(11400000)
    service = paths[SCRIPTS + "DecorationService.cs"].read_text(encoding="utf-8-sig")
    categories, models, skins = (constants(service, field) for field in ("Category", "Model", "Skin"))
    families = unique(master["DecorationCategories"], "CategoryType")
    kinds = unique(master["DecorationModels"], "ModelType")
    entries = unique(master["DecorationSkins"], "SkinType")
    require(categories.keys() == families.keys() and models.keys() == kinds.keys() and skins.keys() == entries.keys(),
            "Decoration enum and master differ")
    story = load(paths["source-lock/story-inventory.json"])
    labels = ui_strings(story["localization"], [v["CategoryNameLocalizeID"] for v in families.values()])
    rules = item_rules(UnityScene(paths[UNLOCK]).read(11400000)["Items"], {r["ID"] for r in story["groups"]})
    require(rules == load(paths["source-lock/unlock-catalog.json"])["decoration"]
            and rules.keys() == set(skins.values()), "Decoration prices or conditions differ")
    assets = load(paths["source-lock/reference-inventory.json"])["assets"]
    by_guid = {guid: path for path, guid in assets.items()}
    require(len(assets) == len(by_guid), "Ambiguous source asset")
    scene = UnityScene(paths[SCENE])
    identifiers = {assets[SCRIPTS + "Bulbul/DecorationModelChanger" + kind + ".cs"]: kind for kind in CHANGERS}
    bindings = controllers(scene, identifiers)
    resources, catalog, defaults, icons = {}, {}, {}, {}
    for number, entry in entries.items():
        model = entry["ModelType"]
        category = kinds[model]["CategoryType"]
        tag = categories[category]
        name = skins[number]
        if entry["IsCategoryDefault"]:
            require(tag not in defaults, "Duplicate default decoration")
            defaults[tag] = name
        label = families[category]["CategoryNameLocalizeID"]
        require(all(labels[label][lang].strip() for lang in FIELDS), "Missing decoration category translation")
        catalog[name] = dict(category=tag, categoryId=category, label=label, model=models[model], modelId=model,
                             skin=number, access=rules[name], default=bool(entry["IsCategoryDefault"]),
                             icon=icon(source, by_guid, icons, entry),
                             targets=appearance(scene, bindings, source, by_guid, resources, category, model, number))
    require(set(bindings) == {v["changer"] for item in catalog.values() for v in item["targets"]},
            "Unaccounted decoration controller")
    summary = dict(categories=len(categories), models=len(models), skins=len(skins), defaults=len(defaults),
                   controllers=len(bindings), resources=len(resources),
                   sprites=sum(v["path"].endswith(".asset") for v in icons.values()),
                   withThumbnail=sum("sprite" in item["icon"] for item in catalog.values()),
                   sourceBytes=sum(v["bytes"] for v in resources.values()),
                   surfaces=dict(Counter(Path(v["path"]).suffix for v in resources.values())),
                   policies=dict(Counter(v["access"]["policy"] for v in catalog.values())))
    report = dict(schemaVersion=1, sourceSHA256=PINNED, defaults=defaults, entries=catalog, resources=resources,
                  icons=icons, summary=summary)
    require(hashlib.sha256(encoded(report)).hexdigest() == CATALOG_PIN, "Decoration source bindings differ")
    return report


def encoded(data):
    return (json.dumps(data, ensure_ascii=False, sort_keys=True, separators=(",", ":")) + "\n").encode("utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("--source", "--dev", "--output"):
        parser.add_argument(flag, type=Path, required=True)
    args = parser.parse_args()
    document = assemble(args.source.absolute(), args.dev.absolute())
    raw = encoded(document)
    with args.output.open("xb") as out:
        out.write(raw)
    print(json.dumps(dict(summary=document["summary"], sha256=hashlib.sha256(raw).hexdigest())))

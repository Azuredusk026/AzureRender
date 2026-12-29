"""Generate a bound multi-clip scene for the Player and layer inspection tools."""
import base64
from pathlib import Path
import shutil
import struct

from bind_animation_actions import write_bindings
from project_data import read, save
from .hinge import TEMPLATE, component, make_asset, quaternion


NODES = ("operator", "swivel", "vent")


def model(cube, path, start, opening, closing, poses):
    make_asset(cube, path)
    asset = read(path)
    asset["nodes"][0]["translation"] = [0, 0, 0]
    asset["nodes"][2]["rotation"] = quaternion(poses[0][0])
    for node, (translation, scale) in zip(asset["nodes"][1:2] + asset["nodes"][3:], start, strict=True):
        node["translation"], node["scale"] = translation, scale
    data = bytearray()

    def accessor(rows, kind):
        offset = len(data)
        for row in rows:
            data.extend(struct.pack("<" + "f" * len(row), *row))
        views, accessors = asset["bufferViews"], asset["accessors"]
        views.append({"buffer": len(asset["buffers"]), "byteOffset": offset, "byteLength": len(data) - offset})
        accessors.append({"bufferView": len(views) - 1, "componentType": 5126, "count": len(rows), "type": kind,
                          "min": list(map(min, zip(*rows))), "max": list(map(max, zip(*rows)))})
        return len(accessors) - 1

    asset["animations"] = []
    for label, span, angles in zip(("rest", "open", "close"), (.25, opening, closing), poses, strict=True):
        times = accessor([(0,), (span / 2,), (span,)], "SCALAR")
        rotations = accessor([quaternion(angle) for angle in angles], "VEC4")
        asset["animations"].append({
            "name": label, "samplers": [{"input": times, "output": rotations, "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}],
        })
    encoded = base64.b64encode(data).decode("ascii")
    asset["buffers"].append({"byteLength": len(data), "uri": "data:application/octet-stream;base64," + encoded})
    save(path, asset)


def prepare(output):
    directory = output / "project"
    shutil.copytree(TEMPLATE, directory, ignore=shutil.ignore_patterns(".azure"))
    assets = directory / "assets"
    cube = assets / "cube.gltf"
    model(cube, assets / "operator.gltf",
          (((0, -.3, 0), (.40, .75, .30)), ((.31, 0, 0), (.58, .16, .18)),
           ((0, .38, 0), (.34, .34, .32))),
          .8, .65, ((0, 0, 0), (0, 70, 0), (0, -54, 0)))
    model(cube, assets / "swivel.gltf",
          (((0, -.25, 0), (.42, .26, .35)), ((.21, 0, 0), (.64, .20, .36)),
           ((.43, .23, 0), (.16, .60, .32))),
          .45, .35, ((0, 0, 0), (0, 38, 0), (0, -30, 0)))
    model(cube, assets / "vent.gltf",
          (((0, -.35, 0), (.22, .56, .27)), ((.35, 0, 0), (.71, .50, .12)),
           ((.65, 0, 0), (.12, .58, .17))),
          .5, .4, ((0, 0, 0), (0, 26, 58), (58, 26, 0)))

    idle = {"name": "idle", "clip": 0, "loop": False}
    states = [idle, {"name": "open", "clip": 1, "loop": False}, {"name": "close", "clip": 2, "loop": False}]
    save(assets / "operator.json", dict(schemaVersion=1, initial="idle", states=[idle], transitions=[]))
    save(assets / "swivel.json", dict(schemaVersion=3, initial="idle", states=states, transitions=[], timeline=[
        {"from": "open", "to": "idle", "afterSeconds": .45, "publishState": True},
        {"from": "close", "to": "idle", "afterSeconds": .35, "publishState": True},
    ]))
    save(assets / "vent.json", dict(schemaVersion=1, initial="idle", states=states, transitions=[]))
    scene = read(assets / "inspection.azurelevel")
    scene.update(id="vent-operator", resources=[dict(id=node, asset=f"assets:/{node}.gltf") for node in NODES])
    scene["nodes"] = [dict(id=node, resourceId=node, components={
        "azure.transform": component("azure.transform", translation=[x, 0, -.7]),
        "azure.animator": component("azure.animator", asset=f"assets:/{node}.json", state="idle"),
    }) for node, x in zip(NODES, (-.92, .08, .96), strict=True)]
    scene["nodes"].append(dict(id="vent-console", components={
        "azure.transform": component("azure.transform"),
        "azure.script": component("azure.script", asset="assets:/action-driver.lua"),
    }))
    save(assets / "vent.azurelevel", scene)
    fixture = Path(__file__).with_name("vent-action-bindings.json")
    config = read(fixture)
    shutil.copyfile(fixture, output / "bindings.json")
    inputs = output / "generated"
    if write_bindings(config, scene, assets, inputs) != "assets:/operator.json":
        raise ValueError("Unexpected operator binding path")
    shutil.copyfile(inputs / "actor-graph.json", assets / "operator.json")
    shutil.copyfile(inputs / "action-driver.lua", assets / "action-driver.lua")
    project = directory / "project.azureproject"
    data = read(project)
    data.update(name="Vent Operator", startupScene="assets:/vent.azurelevel")
    data["runtime"]["input"] = {"open-vent": [70], "close-vent": [71]}
    data["runtime"]["systems"] = [item for item in data["runtime"]["systems"] if item["id"] != "interaction"]
    save(project, data)
    return project

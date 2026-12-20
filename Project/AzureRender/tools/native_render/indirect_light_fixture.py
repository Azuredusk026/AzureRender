"""Portable tests of diffuse transport and finite planar views using a public cube."""
import argparse
import json
from pathlib import Path

MOTION = """function init()
    self.time = 0
end
function update(dt)
    self.time = self.time + dt
    local t = self.time
    local p
    if self.id == "source" then
        p = {math.min(1, math.max(-1, 5 * (t - .3))), 3.5, -1}
    elseif self.id == "observer" then
        p = {math.min(1, math.max(-1, 5 * (t - .3))), 1.25, 5}
    elseif self.id == "lamp" then
        p = {0, t >= .60 and -3 or 3, 1}
    else
        p = {t >= .20 and t < .40 and 0 or 3, 1.505, .5}
    end
    self:set("azure.transform", "translation", p)
end
"""


def _write(path, data):
    with path.open("x", encoding="utf-8") as stream:
        json.dump(data, stream, ensure_ascii=False, indent=2, allow_nan=False)
        stream.write("\n")


def component(name, data, version=1):
    return dict(type=name, version=version, data=data)


def node(name, position, rotation=(0, 0, 0), scale=(1, 1, 1), resource="", components=()):
    xform = component("azure.transform", dict(translation=position, rotation=rotation, scale=scale))
    visible = component("azure.renderable", dict(primitiveIndex=0, visible=bool(resource)))
    return dict(id=name, name=name, parentId="", resourceId=resource,
                components={c["type"]: c for c in (xform, visible, *components)})


def level(mode):
    planar = mode.startswith("mirror")
    point = (0, 3, 1)
    camera = component("azure.camera", dict(enabled=True, priority=10, farPlane=100,
                       nearPlane=.1, fieldOfView=50, projectionOffsetX=0, projectionOffsetY=0), 2)
    nodes = [node("observer", [0, 1.25, 5], (20, 0, 0), components=[camera]),
             node("receiver", (0, -.02, -1), scale=(6, .02, 6), resource="floor"),
             node("lamp", point)]
    if planar:
        reflector = component("azure.planar-reflector", dict(
            enabled=mode not in ("mirror-off", "mirror-camera-off-moving"),
            width=10, height=10, resolutionScale=.5, clipBias=.01,
            receiverThickness=.02, normalThreshold=.9, maxRoughness=.9,
            filterRadius=8 if mode == "mirror-filtered" else 0, strength=1, maxDistance=40))
        if mode in ("mirror-tagged", "mirror-untagged", "mirror-occluded"):
            reflector["data"]["markedOnly"] = True
        if mode == "mirror-range":
            reflector["data"]["maxDistance"] = 6.
        if mode == "mirror-weighted":
            reflector["data"]["strength"] = .5
        nodes.append(node("reflector", (0, 0, -1), (90, 0, 0), components=[reflector]))
        if mode != "mirror-empty":
            height = -3.5 if mode == "mirror-clipped" else 3.5
            xpos = 1.3 if mode == "mirror-moved" else 0
            tags = [component("azure.planar-source", {"enabled": True})] if mode in (
                "mirror-tagged", "mirror-occluded") else []
            nodes.append(node("source", [xpos, height, -1], scale=(.52, .42, .42), resource="red",
                              components=tags))
            if mode == "mirror-occluded":
                nodes.append(node("occluder", (0, 2.645, .08), scale=(.65, .66, .16), resource="wall"))
    else:
        nodes.append(node("receiver-wall", (0, 1.5, -2), scale=(3, 1.5, .1), resource="wall"))
        grid = component("azure.indirect-light-grid", dict(enabled=mode != "off", sizeX=9, sizeY=6, sizeZ=9,
                         spacing=1, intensity=1, bounces=2, responseSeconds=.05))
        nodes.append(node("grid", (-4, -1, -4), components=[grid]))
        patch = component("azure.diffuse-reflector", dict(enabled=True, width=4, height=3,
                          albedo=[.9, .06, .02], emission=[0, 0, 0]))
        nodes.append(node("bounce", (0, .01, 0), (90, 0, 0), components=[patch]))
        blocker = component("azure.indirect-light-blocker", dict(enabled=True, radius=.28,
                            offset=[0, 0, 0], opacity=1))
        nodes.append(node("blocker", (0 if mode == "blocked" else 3, 1.505, .5), components=[blocker]))
    if mode.endswith("moving"):
        moving = ("observer",) if "camera" in mode else ("source",) if planar else ("lamp", "blocker")
        for item in nodes:
            if item["id"] in moving:
                item["components"]["azure.script"] = component("azure.script", {"asset": "assets:/move.lua"})
                if item["id"] in ("source", "observer"):
                    item["components"]["azure.transform"]["data"]["translation"][0] = -1
    lights = [dict(id="point", nodeId="lamp", radius=10, color=[1, 1, 1],
                   enabled=mode != "dark", intensity=.25 if planar else 8)]
    resources = [dict(id=name, asset="assets:/" + name + ".gltf") for name in ("wall", "red", "floor")]
    if mode in ("mirror-hidden", "mirror-fading"):
        resources[1]["asset"] = "assets:/"+mode+".gltf"
    return dict(schemaVersion=1, id="transport", sceneType="character", nodes=nodes, lights=lights,
                renderSettings=dict(platform=False, sceneLighting=True, stylized=False,
                                    innerOutline=False, silhouetteOutline=False), resources=resources)


def create(folder):
    folder = Path(folder)
    assets = folder / "assets"
    assets.mkdir(parents=True)
    (assets / "move.lua").write_text(MOTION, encoding="utf-8")
    _write(folder / "test.azureproject", dict(schemaVersion=1, id="transport", name="Transport",
           mounts=[dict(name="assets", path="assets")], startupScene="assets:/scene.azurelevel"))
    cube = Path(__file__).resolve().parents[2] / "assets_public/scene_inspector/assets/cube.gltf"
    for name, color, roughness, metallic in (("floor", [.68, .68, .68], .32, .95),
                                            ("wall", [.72, .72, .72], .65, 0),
                                            ("red", [1., .02, .01], .5, 0)):
        data = json.loads(cube.read_bytes())
        data["materials"][0].update(name=name, pbrMetallicRoughness={
            "baseColorFactor": [*color, 1], "metallicFactor": metallic, "roughnessFactor": roughness})
        if name == "red":
            data["materials"][0]["emissiveFactor"] = [.6, .01, 0]
        _write(assets / (name + ".gltf"), data)
        if name == "red":
            data["extensionsUsed"] = ["AZURE_node_opacity"]
            for variant, opacity in (("mirror-hidden", 0.), ("mirror-fading", .5)):
                data["nodes"][0]["extensions"] = {
                    "AZURE_node_opacity": dict(schemaVersion=1, opacity=opacity)}
                _write(assets / (variant + ".gltf"), data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("mode", choices=("on", "off", "blocked", "dark", "moving", "mirror-moving", "mirror", "mirror-off",
                                        "mirror-filtered", "mirror-empty", "mirror-clipped", "mirror-moved",
                                        "mirror-tagged", "mirror-untagged", "mirror-occluded", "mirror-range",
                                        "mirror-camera-moving", "mirror-camera-off-moving"))
    args = parser.parse_args()
    create(args.directory)
    _write(args.directory / "assets/scene.azurelevel", level(args.mode))

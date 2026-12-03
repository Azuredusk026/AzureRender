"""Author the animated glTF used by the RoomScene weather study."""

import base64
import random
import struct

RAIN = "room-window-rain"
WEATHER_INPUT = "room-toggle-rain"
DROPS = 36
PERIOD = 1.25
BOTTOM, TOP = .98, 1.93
FIRST_Z, LAST_Z = -1.82, .80
SPEED = (TOP - BOTTOM) / PERIOD
FADE_SECONDS = .3
ENVELOPE = "rain-envelope"
OPACITY = "AZURE_node_opacity"
STATES = ("dry", "fading-in", "wet", "fading-out")


def rain_graph():
    return {
        "schemaVersion": 5,
        "initial": "dry",
        "states": [{"name": name, "clip": index, "loop": False}
                   for index, name in enumerate(STATES, 1)],
        "transitions": [],
        "timeline": [
            {"from": "fading-in", "to": "wet", "afterSeconds": FADE_SECONDS, "publishState": True},
            {"from": "fading-out", "to": "dry", "afterSeconds": FADE_SECONDS, "publishState": True},
        ],
        "clipLayers": [{
            "id": "rain-fall", "clip": 0,
            "bones": [f"{ENVELOPE}/drop-{index + 1:02}" for index in range(DROPS)],
        }],
    }


def rain_asset():
    views = []
    accessors = []
    payload = bytearray()

    def accessor(shape, values, *, indices=False, bounds=False):
        payload.extend(bytes(-len(payload) % 4))
        offset = len(payload)
        encoding = "H" if indices else "f"
        width = {"SCALAR": 1, "VEC3": 3}[shape]
        for value in values:
            payload.extend(struct.pack("<" + encoding * width, *value))
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(payload) - offset})
        entry = {"bufferView": len(views) - 1, "componentType": 5123 if indices else 5126,
                 "count": len(values), "type": shape}
        if bounds:
            entry["min"] = [min(column) for column in zip(*values, strict=True)]
            entry["max"] = [max(column) for column in zip(*values, strict=True)]
        accessors.append(entry)
        return len(accessors) - 1

    positions = accessor("VEC3", ((0, .055, -.006), (0, -.055, .012),
                                   (0, -.055, .022), (0, .055, .004)), bounds=True)
    normals = accessor("VEC3", ((-1, 0, 0),) * 4)
    triangles = accessor("SCALAR", ((0,), (1,), (2,), (0,), (2,), (3,)), indices=True)
    piece = {"attributes": {"POSITION": positions, "NORMAL": normals}, "indices": triangles, "material": 0}
    material = {
        "alphaMode": "BLEND", "doubleSided": True,
        "pbrMetallicRoughness": {"baseColorFactor": [.61, .79, .96, .55], "metallicFactor": 0,
                                "roughnessFactor": 1},
        "extras": {"azureRenderMaterial": {"schemaVersion": 2, "class": "overlay", "features": ["overlay"]}},
    }
    nodes = []
    samplers = []
    channels = []
    weather_seed = random.Random(7219)
    for index in range(DROPS):
        z = FIRST_Z + (LAST_Z - FIRST_Z) * (index + weather_seed.random()) / DROPS
        wrap = weather_seed.uniform(.07, PERIOD - .07)
        seconds = accessor("SCALAR", ((0,), (wrap - .001,), (wrap,), (PERIOD,)), bounds=True)
        initial = (0, BOTTOM + SPEED * wrap, z)
        waypoints = accessor("VEC3", (initial, (0, BOTTOM, z), (0, TOP, z), initial))
        nodes.append({"name": f"drop-{index + 1:02}", "mesh": 0, "translation": initial})
        samplers.append({"input": seconds, "output": waypoints, "interpolation": "LINEAR"})
        channels.append({"sampler": index, "target": {"node": index, "path": "translation"}})

    envelope = len(nodes)
    nodes.append({"name": ENVELOPE, "children": list(range(DROPS)),
                  "extensions": {OPACITY: {"schemaVersion": 1, "opacity": 0}}})
    opacity_times = accessor("SCALAR", ((0,), (FADE_SECONDS,)), bounds=True)
    animations = [{"name": "rain-fall", "samplers": samplers, "channels": channels}]
    for name, (start, end) in zip(STATES, ((0, 0), (0, 1), (1, 1), (1, 0)), strict=True):
        opacity = accessor("SCALAR", ((start,), (end,)))
        animations.append({
            "name": name,
            "samplers": [{"input": opacity_times, "output": opacity, "interpolation": "LINEAR"}],
            "channels": [],
            "extensions": {OPACITY: {"schemaVersion": 1, "channels": [{"node": envelope, "sampler": 0}]}},
        })

    encoded = base64.b64encode(payload).decode("ascii")
    return {
        "asset": {"version": "2.0", "generator": "AzureRender RoomScene Weather Study"},
        "extensionsUsed": [OPACITY],
        "scene": 0, "scenes": [{"nodes": [envelope]}], "nodes": nodes,
        "meshes": [{"primitives": [piece]}], "materials": [material],
        "animations": animations,
        "buffers": [{"uri": "data:application/octet-stream;base64," + encoded, "byteLength": len(payload)}],
        "bufferViews": views, "accessors": accessors,
    }

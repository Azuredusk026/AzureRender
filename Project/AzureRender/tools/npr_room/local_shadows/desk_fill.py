"""Write a separate room fill-shadow candidate from a validated level."""
import argparse
from copy import deepcopy
import json
from pathlib import Path


def candidate(level, bindings, enabled, *, template=None):
    result = deepcopy(level)
    nodes = result["nodes"]
    lamp, = (v for v in nodes if v["id"] == bindings["lamp"])
    fill, = (v for v in nodes if v["id"] == bindings["bounce"])
    light, = (v for v in result["lights"] if v["id"] == bindings["bounce"])
    key = "azure.object-shadow"
    if template is None:
        template = lamp["components"][key]
    if (light["nodeId"] != fill["id"] or fill.get("resourceId") or key in fill["components"]
            or light["shape"]["type"] != "point" or light["radius"] != 1
            or template["version"] != 1 or template["data"]["atlasPage"] != 8):
        raise ValueError("Expected unshadowed metre-radius fill and automatic atlas allocation")
    light["shape"].update(type="spot", direction=[0, -1, 0], innerCone=1.3, outerCone=1.5)
    component = deepcopy(template)
    component["data"].update(enabled=enabled, normalBias=0.026, lightBias=0.008,
                             filterRadiusX=0.375, filterRadiusY=0.375)
    fill["components"][key] = component
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--control", action="store_true")
    args = parser.parse_args()
    config = Path(__file__).resolve().parents[1] / "local-shadows.json"
    value = candidate(json.loads(args.source.read_bytes()), json.loads(config.read_bytes()), not args.control)
    with args.output.open("x", encoding="utf8", newline="\n") as out:
        json.dump(value, out, ensure_ascii=False, indent=2)
        out.write("\n")

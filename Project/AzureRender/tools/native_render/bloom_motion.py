"""Create an eight-second, seamless scene-camera pass for the procedural light lab."""
import argparse
import json
from pathlib import Path

from native_render.bloom_lab import create


CAMERA = """function init()
    self.elapsed = 0
end

function update(dt)
    local phase = self.elapsed * math.pi / 4
    local yaw = 16 * math.sin(phase)
    local angle = math.rad(yaw)
    local pan = .23 * math.sin(phase)
    self:set('azure.transform', 'translation',
             {5 * math.sin(angle) + pan, .04 * (1 - math.cos(phase)), 5 * math.cos(angle)})
    self:set('azure.transform', 'rotation', {0, yaw, 0})
    self.elapsed = self.elapsed + dt
end
"""

FILL = """function init()
    self.elapsed = 0
end

function update(dt)
    local phase = self.elapsed * math.pi / 4
    local sweep = .5 * (1 - math.cos(phase))
    self:set('azure.transform', 'translation',
             {-.25 - 2.55 * sweep, 1.9 - 2.28 * sweep, 1.4 - .52 * sweep})
    self.elapsed = self.elapsed + dt
end
"""


def motion_project(output: Path):
    create(output, balanced=True, spatial=True)
    scene = output / "level.azurelevel"
    level = json.loads(scene.read_bytes())
    nodes = {node["id"]: node for node in level["nodes"]}
    for node, script in (("camera", CAMERA), ("fill", FILL)):
        file = output / (node + ".lua")
        file.write_text(script, encoding="utf-8")
        nodes[node]["components"]["azure.script"] = {
            "type": "azure.script", "version": 1, "data": {"asset": "assets:/" + file.name}}
    scene.write_text(json.dumps(level, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    motion_project(parser.parse_args().output)

"""Stage the original operator, vent and independent gesture clocks for the authoring test."""

import argparse
from pathlib import Path

from test_bound_animation_player import prepare
from test_editor_story_choice import read, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    project = prepare(args.output.resolve())
    graph_path = project.parent / "assets/operator.json"
    graph = read(graph_path)
    graph["schemaVersion"] = 5
    graph["clipLayers"] = [
        {"id": "gesture", "clip": 1, "bones": ["mount/hinge"], "loop": False, "restartOn": ["open"]},
        {"id": "companion", "clip": 0, "bones": ["mount/base"]},
    ]
    save(graph_path, graph)
    print(project)


if __name__ == "__main__":
    main()

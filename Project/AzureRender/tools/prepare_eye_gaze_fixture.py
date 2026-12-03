"""Stage the original operator model with two editable eye nodes."""

import argparse
from pathlib import Path

from test_bound_animation_player import prepare
from test_editor_story_choice import read, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    project = prepare(args.output.resolve())
    path = project.parent / "assets/operator.gltf"
    model = read(path)
    nodes = model["nodes"]
    head = nodes[4]
    assert head["name"] == "tip" and not head.get("children")
    head["children"] = [len(nodes), len(nodes) + 1]
    for name, horizontal in (("left-eye", -.42), ("right-eye", .42)):
        nodes.append({"name": name, "translation": [horizontal, .22, 1.04],
                      "scale": [.15, .16, .1], "mesh": 2})
    save(path, model)
    print(path)


if __name__ == "__main__":
    main()

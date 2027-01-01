"""Run the original Visual Novel exercises with Azure Studio's Window menu paths."""

import argparse
from contextlib import contextmanager
from functools import partial
from importlib import import_module
from pathlib import Path
import sys
import time

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "examples/visual-novel/tests"))
sys.path.insert(0, str(ENGINE / "tools"))
sys.path.insert(0, str(ENGINE / "tests/python"))
from graph_input import Canvas, story_wire
from workbench_host import editor


class StudioMenus:
    """Use real menu paths and wait for the Project index before history edits."""

    def __init__(self, client):
        self.client = client

    def __getattr__(self, name):
        return getattr(self.client, name)

    def edit(self, command, **parameters):
        if command in ("history.undo", "history.redo"):
            # Project scans changed files every 300 ms. Let the scan settle
            # before the host queries the base version. Never replay an edit.
            start = time.monotonic()
            while True:
                self.client.frames(4)
                elapsed = time.monotonic() - start
                if elapsed >= .35 and not self.client.workspace()["contentNavigation"]["statistics"]["refreshing"]:
                    break
                assert elapsed < 10, "Project index did not settle after the story changed"
        return self.client.edit(command, **parameters)

    def click(self, target, **fields):
        client = self.client
        if target == "tab.story-writing" and target not in client.workspace()["widgets"]:
            client.click("menu.View")
            client.click("menu.window.narrative")
            client.click("panel.story-writing")
            client.frames()
            assert client.workspace()["panels"]["story-writing"]["open"]
        elif target == "layout.workbench" and target not in client.workspace()["widgets"]:
            client.click("menu.window.layout")
        client.click(target, **fields)


class HotspotMenus(StudioMenus):
    """Draw the rectangle in Explore, then connect its output on the graph."""

    def __init__(self, client, source):
        super().__init__(client)
        self.source = source
        self.drawing = None

    def call(self, op, **fields):
        if op == "input":
            fields.setdefault("domain", "editor")
        return self.client.call(op, **fields)

    def prepare_destination(self):
        # The example contains a legacy quiet -> pan return. New connections
        # may not close a cycle. Make quiet a terminal in the working copy
        # with Alt+click before recording the baseline of the drawing exercise.
        state = self.edit("story.describe")["document"]
        nodes = {row["id"]: i for i, row in enumerate(state["nodes"], 1)}
        quiet = nodes["quiet"]
        if any(row["id"] == "area-1" for row in state["hotspots"]):
            assert "next" not in state["nodes"][quiet - 1]
            return
        assert state["nodes"][quiet - 1]["next"] == "pan"
        original = self.source.read_bytes()
        story_wire(self, "pan", 1, "quiet", rejected=True)
        assert self.source.read_bytes() == original
        graph = Canvas(self, "story.graph", "story.graph")
        point = graph.point(f"out.{quiet}.1")
        graph.mouse(point)
        graph.mouse(point, True, alt=True)
        graph.mouse(point)
        after = self.edit("story.describe")
        assert not after["pendingRoutes"]
        assert after["document"]["hotspots"] == state["hotspots"]
        assert "next" not in after["document"]["nodes"][quiet - 1]
        assert self.source.read_bytes() != original

    def click(self, target, **fields):
        if target == "story.mode.explore":
            self.prepare_destination()
        if target == "story.hotspot.selector" and self.edit("story.source.status")["pendingRoutes"]:
            # Undo of the first connection leaves the original unconnected
            # rectangle. Discard it before the exercise starts drawing a copy.
            before = self.source.read_bytes()
            self.client.click("story.overflow")
            self.client.click("story.graph.discard")
            assert not self.edit("story.source.status")["pendingRoutes"]
            assert before == self.source.read_bytes()
        super().click(target, **fields)
        if target in ("story.hotspot.add", "story.hotspot.copy"):
            self.drawing = self.source.read_bytes()

    def input(self, action, **fields):
        self.client.input(action, **fields)
        if action == "key" and fields.get("key") == "Escape":
            self.drawing = None
        if self.drawing is None or action != "mouse" or fields["down"]:
            return
        assert self.source.read_bytes() == self.drawing
        self.drawing = None
        state = self.edit("story.describe")
        assert state["pendingRoutes"]
        rows = state["document"]["hotspots"]
        index, = [i for i, row in enumerate(rows) if "node" not in row]
        area = rows[index]
        # Follow the destination of the inspected branch in this example.
        target, = [row["node"] for row in rows if row["id"] == "inspect-beacon"]
        self.client.click("story.mode.writing")
        self.client.frames(8)
        story_wire(self, area["source"], 1000 + index, target)
        self.client.click("story.mode.explore")
        self.client.frames(8)
        after = self.edit("story.describe")
        assert not after["pendingRoutes"]
        assert after["document"]["hotspots"][index] == dict(area, node=target)
        self.client.click("story.hotspot.selector")
        self.client.click("story.hotspot.choose." + area["id"])


@contextmanager
def studio_editor(settings, *args, case, **kwargs):
    with editor(settings, *args, **kwargs) as client:
        if case == "hotspots":
            yield HotspotMenus(client, settings.project.parent / "assets/story.azluadata")
        else:
            yield StudioMenus(client)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--case", required=True, choices=("timeline", "hotspots", "workbench"))
    parser.add_argument("--dpi", type=float, default=1.)
    args = parser.parse_args()
    if args.case == "workbench" and args.dpi != 1.:
        parser.error("The workbench exercise uses a fixed scale of 1.")
    exercise = import_module("check_" + args.case)
    # Keep the example's startup, input, assertions, reopen and shutdown checks.
    # Supply current menu navigation, port wiring and Project refresh timing.
    original = exercise.editor
    exercise.editor = partial(studio_editor, case=args.case)
    try:
        scale = () if args.case == "workbench" else (args.dpi,)
        exercise.run(args.executable.resolve(strict=True), args.output.resolve(), *scale)
    finally:
        exercise.editor = original


if __name__ == "__main__":
    main()

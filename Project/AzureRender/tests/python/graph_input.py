"""Replay actual mouse and keyboard events at the canvas's projected anchors."""
from editor_test_host import EditorHost


class GraphHost(EditorHost):
    def edit(self, command, passed=True, **parameters):
        # Asset refresh can race the version query. Repeat observations only.
        reads = {"workbench.sequence", "story.source.status", "story.command.list",
                 "story.describe", "story.check", "mg.describe", "animator.describe"}
        if not passed or command not in reads or parameters:
            return super().edit(command, passed, **parameters)
        for attempt in range(3):
            try:
                return super().edit(command)
            except AssertionError as error:
                if "StaleVersion" not in str(error) or attempt == 2:
                    raise
                self.frames(4)


def center(rect):
    x, y, width, height = rect
    return x + width / 2, y + height / 2


def delta(p, origin):
    return [round(a-b, 2) for a, b in zip(p, origin)]


def plus(p, offset):
    return [a+b for a, b in zip(p, offset)]


def open_panel(host, panel, widget):
    state = host.workspace()
    if not state["panels"][panel]["open"]:
        host.click("panel." + panel)
        state = host.workspace()
    if widget not in state["widgets"] and "tab." + panel in state["widgets"]:
        host.click("tab." + panel)
        state = host.workspace()
    assert widget in state["widgets"], (panel, state["panels"][panel], state["uiErrors"])


class Canvas:
    def __init__(self, host, prefix, target=None):
        self.host = host
        self.prefix = prefix + "."
        self.target = target or self.prefix + "canvas"

    def widgets(self):
        state = self.host.workspace()
        assert not state["uiErrors"], state["uiErrors"]
        return state["widgets"]

    def point(self, key, widgets=None):
        rows = widgets or self.widgets()
        name = self.prefix + key
        assert name in rows, (name, [i for i in rows if i.startswith(self.prefix)][:70])
        return center(rows[name])

    def event(self, action, **kwargs):
        self.host.call("input", event=dict(action=action, **kwargs))
        self.host.frames(3)

    def mouse(self, point, down=False, button="left", **modifiers):
        origin = center(self.widgets()[self.target])
        self.event("mouse", target=self.target, offset=delta(point, origin), down=down,
                   button=button, **modifiers)

    def key(self, name, **modifiers):
        self.event("key", key=name, down=True, **modifiers)
        self.event("key", key=name, down=False)

    def drag(self, start, end, button="left", hover=None):
        self.mouse(start, button=button)
        self.mouse(start, True, button=button)
        self.mouse(plus(start, [(v-u)*.45 for u, v in zip(start, end)]), True, button=button)
        self.mouse(end, True, button=button)
        if hover:
            hover()
        self.mouse(end, button=button)
        self.host.frames(3)

    def wire(self, source, target, *, rejected=False, offset=(0, 0), hover=None):
        rows = self.widgets()
        start, end = self.point(source, rows), self.point(target, rows)

        def check():
            preview = self.widgets()
            expected = "rejected" if rejected else "snap"
            assert self.prefix+"preview" in preview, (source, target, "missing preview")
            assert self.point(expected, preview) == end, (source, target, "wrong magnetic endpoint")
            assert self.prefix+("snap" if rejected else "rejected") not in preview
            if hover:
                hover()

        self.drag(start, plus(end, offset), hover=check)
        assert self.prefix+"preview" not in self.widgets()
        return [start, end]


def story_wire(host, source, output, destination, pin=1, **options):
    host.click("story.graph.fit")
    nodes = host.edit("story.describe")["document"]["nodes"]
    index = {row["id"]: i for i, row in enumerate(nodes, 1)}
    return Canvas(host, "story.graph", "story.graph").wire(
        f"out.{index[source]}.{output}", f"in.{index[destination]}.{pin}", **options)

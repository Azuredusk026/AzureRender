"""Check the six asset bars and action menus together in Traditional Chinese."""
from PIL import Image

from plugin_host import arguments, engine_paths, report, screenshot, wait_for
from animator_material_graph_window import check_field
from graph_input import Canvas, GraphHost, open_panel
from test_editor_plugins import copy_project


# The stable command names must survive both a language and a DPI change.
PANELS = [
    ("narrative", "story-writing", "story", "故事圖", "story", "asset.save",
     ("choice.open", "variable.open", "cast.open", "check", "locale.export", "locale.kit",
      "asset.open", "asset.revert", "source.watch", "source.reload", "workspace.expand")),
    ("animator-graph", "animator-graph", "animator", "動畫控制器", "animator-controller", "save",
     ("reload", "copy", "expand", "undo", "redo")),
    ("material-graph", "material-graph", "mg", "著色器圖", "shader-graph", "binding.save",
     ("add", "browse", "folder", "expand", "undo", "redo")),
    ("ui-editor", "ui-hierarchy", "ui", "UI 建構工具", "ui-document", "save",
     ("open", "new", "revert")),
    ("audio-mixer", "audio-mixer", "audio", "音訊混音器", "audio-mixer-preset", "save",
     ("load", "copy", "clear", "undo", "redo", "reset", "expand")),
    ("vfx-editor", "vfx-editor", "vfx", "粒子系統", None, "save",
     ("release", "undo", "redo")),
]


CONTROLS = {
    "story": ("mode.writing", "mode.timeline", "play-story", "play-options", "graph.search", "graph.fit"),
    "animator": ("play", "step", "reset", "layers"),
    "mg": ("graph", "cameras", "fit"),
    "ui": ("insert", "attach", "undo", "redo"),
    "audio": ("play", "stop", "step", "device"),
    "vfx": ("play", "step", "reset", "seek"),
}


def verify_columns(prefix, widgets):
    # The initial Story and Particle documents expose their inspector immediately.
    # Other plugins exercise selected elements, states and channels in their own tests.
    labels = {"story": ("speaker", "dialogue", "duration", "branches"),
              "vfx": ("rate", "lifetime", "lifetimeMin")}
    columns = {}
    for label in labels.get(prefix, ()):
        control = "branch.add" if label == "branches" else label
        left, top, text_width, text_height = widgets[f"{prefix}.label.{label}"]
        x, y, width, height = widgets[f"{prefix}.{control}"]
        assert left + text_width < x and y <= top + text_height/2 <= y + height, (prefix, label)
        assert .29 <= (x - left)/(x + width - left) <= .36, (prefix, label, left, x, width)
        columns[label] = (left, x, x + width)
    assert all(max(values) - min(values) <= 1 for values in zip(*columns.values())), columns
    return columns


def verify(host, row):
    _, panel, prefix, _, asset, _, _ = row
    if asset:
        host.click("menu.Assets")
        host.click("menu.assets.new")
        host.click("asset.new." + asset)
        if asset != "story":
            # These create a disk asset and select it in Project. Double-click to open.
            selected, = host.workspace()["contentNavigation"]["selected"]
            wait_for(host, lambda ws: "asset." + selected in ws["widgets"], 5)
            for _ in range(2):
                host.call("input", event=dict(action="click", target="asset." + selected))
                host.frames(3)
    else:
        host.click("tab.assets")
        open_panel(host, panel, "vfx.create")
        host.click("vfx.create")
        wait_for(host, lambda ws: "vfx.pause" in ws["widgets"], 5)
        host.frames(36)
        host.click("vfx.pause")
    more = prefix + ".overflow"
    host.frames(10)
    open_panel(host, panel, more)
    if prefix in ("animator", "mg"):
        node = "animator.node.2" if prefix == "animator" else "mg.node.1"
        wait_for(host, lambda ws: prefix + ".canvas" in ws["widgets"] and node in ws["widgets"], 5)
        host.click(node)
        host.frames(6)
        check_field(host, "animator.state.rename" if prefix == "animator" else "mg.field.color")
    result = inspect_panel(host, row, 1.25)
    # The host restores its default tab after a scale change. Reactivate the
    # existing document through its tab, with the original selection intact.
    result["scaled"] = {}
    for scale in (2., 3.):
        host.edit("settings.set", name="editor.scale", value=scale)
        host.frames(20)
        open_panel(host, panel, more)
        host.frames(10)
        result["scaled"][str(int(scale * 100))] = inspect_panel(host, row, scale)
    host.edit("settings.set", name="editor.scale", value=1.25)
    host.frames(20)
    return result


def inspect_panel(host, row, scale):
    _, panel, prefix, title, _, save, actions = row
    bar, save, more = [prefix + "." + key for key in ("toolbar", save, "overflow")]
    state = wait_for(host, lambda ws: {bar, save, more} <= ws["widgets"].keys(), 6)
    assert state["panels"][panel]["title"] == title + "###" + panel, state["panels"][panel]
    widgets = state["widgets"]
    dpi = state["dpi"]
    assert abs(dpi - scale) < .01, dpi
    x, y, width, height = widgets[bar]
    sx, sy, sw, sh = widgets[save]
    mx, my, mw, mh = widgets[more]
    assert abs(height - 28 * dpi) <= 1, (prefix, widgets[bar])
    assert sy + sh <= y <= sy + 2 * sh, (prefix, widgets[save], widgets[bar])
    assert abs(sx + sw - x - width) <= 2 and abs(mx + mw - x - width) <= 2
    assert y <= my < my + mh <= y + height + 1
    controls = [prefix + "." + name for name in CONTROLS[prefix]] + [more]
    right = x
    for key in controls:
        left, top, w, h = widgets[key]
        assert left >= right - 1 and w > 0 and y <= top < top + h <= y + height + 1, (key, widgets[key])
        right = left + w
    hidden = {prefix + "." + action for action in actions}
    assert hidden.isdisjoint(widgets), hidden.intersection(widgets)
    columns = verify_columns(prefix, widgets) if scale == 1.25 else {}
    name = prefix + "-traditional" + ("" if scale == 1.25 else f"-{int(100 * scale)}")
    panel_shot = screenshot(host, name)
    host.click(more)
    host.frames(9)
    menu = wait_for(host, lambda ws: hidden <= ws["widgets"].keys(), 5)["widgets"]
    with Image.open(panel_shot) as frame:
        for key in hidden | {key for key in menu.keys() - widgets.keys() if key.startswith(prefix + ".")}:
            left, top, w, h = menu[key]
            assert 0 <= left < left + w <= frame.width and 0 <= top < top + h <= frame.height, (key, menu[key])
    menu_shot = screenshot(host, name + "-menu")
    Canvas(host, bar, prefix).key("Escape")
    wait_for(host, lambda ws: hidden.isdisjoint(ws["widgets"]), 4)
    return dict(title=title, toolbar=widgets[bar], save=widgets[save], menu=sorted(hidden), columns=columns,
                controls={key: widgets[key] for key in controls}, captures=[panel_shot.name, menu_shot.name])


def exercise(executable, root):
    project = copy_project(engine_paths.ROOT / "examples/empty-3d", root / "project", [p[0] for p in PANELS])
    results = {}
    with GraphHost(executable, project, root / "editor", startup_timeout=60) as host:
        host.edit("settings.set", name="editor.language", value=1)
        host.edit("settings.set", name="editor.scale", value=1.25)
        host.frames(16)
        for row in PANELS:
            results[row[1]] = verify(host, row)
        assert not host.workspace()["uiErrors"]
    report(root, results)


if __name__ == "__main__":
    exercise(*arguments())

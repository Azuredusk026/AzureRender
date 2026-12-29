"""Attach opt-in atlas witnesses to a room's existing controls."""

from html import escape
import re

from tools.npr_room.room_ui_project import replace_once


def sprite_geometry(size, entry):
    """Convert a lower-left atlas rectangle and logical padding to RCSS coordinates."""
    atlas_width, atlas_height = size
    texture = entry["textureRectangle"]
    logical = entry["logicalRectangle"]
    offset = entry["textureOffset"]
    x, bottom, width, height = (round(texture[key]) for key in ("x", "y", "width", "height"))
    canvas_width, canvas_height = (round(logical[key]) for key in ("width", "height"))
    left, bottom_margin = (round(offset[key]) for key in ("x", "y"))
    top = canvas_height - height - bottom_margin
    if not (0 <= x < x + width <= atlas_width and 0 <= bottom < bottom + height <= atlas_height
            and 0 <= left <= canvas_width - width and 0 <= top <= canvas_height - height):
        raise ValueError("Atlas rectangle or logical bounds are invalid")
    return (x, atlas_height - bottom - height, width, height), (
        100 * left / canvas_width, 100 * top / canvas_height,
        100 * width / canvas_width, 100 * height / canvas_height)


STYLE = """#atlas-compat-switch {
    position: absolute; left: 22vh; top: 3.7vh; padding: .7vh 1.1vh;
    color: #f4faff; background-color: #123f50; tab-index: auto;
}
#atlas-compat-switch:focus, #atlas-compat-switch:hover { background-color: #2e6979; }
.atlas-compat-witness {
    display: none; position: absolute; width: 3.55vh; height: 3.55vh;
    left: -.6vh; top: -.65vh; z-index: 17; pointer-events: none;
    border: .15vh #63bad5; background-color: #142631;
}
#room-interface.atlas-compat .atlas-compat-witness { display: block; }
.atlas-compat-witness img { position: absolute; pointer-events: none; }
.atlas-compat-witness .atlas-compat-hover, .atlas-compat-witness .atlas-compat-live { display: none; }
.atlas-compat-control:hover .atlas-compat-normal { display: none; }
.atlas-compat-control:hover .atlas-compat-hover { display: block; }
.atlas-compat-control:hover .atlas-compat-witness { border-color: #ffcb78; }
.atlas-compat-control.atlas-compat-on .atlas-compat-witness { border-color: #72e9b3; }
.atlas-compat-control.atlas-compat-on .atlas-compat-normal,
.atlas-compat-control.atlas-compat-on .atlas-compat-hover { display: none; }
.atlas-compat-control.atlas-compat-on .atlas-compat-live { display: block; }
"""


def compile_atlas(document, atlas_filename, size, bindings):
    """Mount neutral source samples inside the actual hit targets without replacing their faces."""
    if not re.fullmatch(r"[a-z0-9-]+\.png", atlas_filename):
        raise ValueError("Expected a relative atlas filename")
    names = set()
    rules, mapping = [], []
    for index, (identity, states) in enumerate(bindings.items()):
        if not re.fullmatch(r"[a-z0-9-]+", identity) or identity in names:
            raise ValueError("Invalid or duplicate control identifier")
        names.add(identity)
        if set(states) != {"normal", "hover", "live"}:
            raise ValueError("Expected normal, hover and live atlas entries")
        starts, = re.findall(rf'<[a-z]+\b[^>]*\sid="{identity}"[^>]*>', document)
        css_class = re.search(r'\sclass="([^"]*)"', starts)
        if css_class:
            tag = starts[:css_class.end(1)] + " atlas-compat-control" + starts[css_class.end(1):]
        else:
            tag = starts[:-1] + ' class="atlas-compat-control">'
        parts, result = [], {}
        for state, entry in states.items():
            sprite = f"compatibility-{index}-{state}"
            rectangle, placement = sprite_geometry(size, entry)
            rules.append(f"    {sprite}: {' '.join(str(value) + 'px' for value in rectangle)};")
            position = " ".join(f"{name}: {value:.3f}%;"
                                for name, value in zip(("left", "top", "width", "height"), placement, strict=True))
            parts.append(f'<img class="atlas-compat-{state}" sprite="{sprite}" style="{position}"/>')
            result[state] = {"rectangle": rectangle, "logicalPlacementPercent": placement}
        witness = '<span class="atlas-compat-witness" aria-hidden="true">' + "".join(parts) + "</span>"
        document = replace_once(document, starts, tag + witness)
        mapping.append({"control": identity, "variants": result})
    marker = '<div id="opening-room-facilities">'
    launch = '<button id="atlas-compat-switch" data-action="atlas-compat-toggle">图集校验</button>'
    document = replace_once(document, marker, marker + "\n" + launch)
    sheet = "@spritesheet compatibility {\n    src: " + escape(atlas_filename) + ";\n" + "\n".join(rules) + "\n}\n"
    before, after = document.rsplit("</style>", 1)
    return before + STYLE + sheet + "</style>" + after, mapping


def switch_controller(program):
    """Bind the diagnostic switch to the existing room scene's update."""
    marker = "local roomWorkstation\n"
    program = replace_once(program, marker, marker + "local atlasCompatibility = false\n")
    marker = "    local languageChanged = roomLanguage and roomLanguage:update()"
    return replace_once(program, marker, """    if self:pressed("atlas-compat-toggle") then
        atlasCompatibility = not atlasCompatibility
        self:ui_class("room-interface", "atlas-compat", atlasCompatibility)
    end
""" + marker)

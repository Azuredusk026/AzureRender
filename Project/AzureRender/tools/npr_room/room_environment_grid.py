"""Add scrolling environment controls to a private, mounted UI atlas."""
import argparse
import json
from pathlib import Path
import re
import shutil
import struct

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import META_GUID, digest, text
from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.sprite_catalog import rect_within


def sprites(assets, atlas, keys):
    expected = digest(atlas)
    source, = (p for p in (assets / "Texture2D").glob("*UIAtlas*.png") if digest(p) == expected)
    guid = META_GUID.search(text(source.with_suffix(".png.meta")))[1]
    with source.open("rb") as stream:
        width, height = struct.unpack(">II", stream.read(24)[16:24])
    declarations = []
    for key in sorted(keys):
        if not re.fullmatch("[a-z0-9_]+", key):
            raise ValueError("Invalid sprite identifier")
        scene = UnityScene(assets / "Sprite" / f"t_ui_{key}.asset")
        identity, = (i for i, entry in scene.documents.items() if entry[0] == 213)
        renderer = scene.read(identity)["m_RD"]
        rect = renderer["textureRect"]
        if (renderer["texture"]["guid"] != guid or renderer["settingsRaw"] not in (3, 67)
                or not rect_within(rect, {"width": width, "height": height})):
            raise ValueError(f"Expected an upright region of the mounted atlas for {key}")
        x, y, w, h = (round(rect[k]) for k in ("x", "y", "width", "height"))
        declarations.append(f"    env-{key.replace('_', '-')}: {x}px {height-y-h}px {w}px {h}px;")
    return "\n".join(declarations)


def menu(document, data, declarations):
    styles = [(ASSETS / "environment-grid.rcss").read_text(encoding="utf8")]

    def button(action, key):
        styles.append(f"#{action} .env-glyph {{ decorator: image(env-{key.replace('_', '-')} contain); }}")
        return (f'<button id="{action}" data-action="{action}"><span class="env-glyph"></span>'
                f'<span class="env-name" id="{action}-name"></span><span class="env-lock"></span></button>')

    marker = 'src: "private-source-atlas-0.png";'
    document = replace_once(document, marker, marker + "\n" + declarations)
    for index, key in enumerate(data["views"]):
        action = f"room-select-window-reference-window-{index}"
        document, n = re.subn(f'<button id="{action}" data-action="{action}">[^<]*</button>',
                              button(action, key), document)
        if n != 1:
            raise ValueError(f"Missing or repeated view action {action}")
    document = replace_once(document, '<span id="ambient-title"></span>',
                            '<div id="ambient-mix"><span id="ambient-title"></span>')
    start, rest = document.split('<div id="ambient-rows">')
    start += "</div>"
    rows, end = rest.split("</div>", 1)
    actual = re.findall(r'data-action="ambient-select-(\d+)"', rows)
    expected = [index for group in data["sounds"].values() for index in group]
    if sorted(actual) != sorted(expected) or len(expected) != len(set(expected)):
        raise ValueError("Ambient catalogue mismatch")
    slots = "".join(f'<button id="ambient-preset-{i}" data-action="ambient-preset-{i}">{i}</button>'
                    for i in range(1, data["presetCount"] + 1))
    controls = ['<div id="ambient-rows">']
    for section, group in data["sounds"].items():
        controls.append(f'<span class="window-section" id="sounds-{section}"></span>')
        controls.extend(button(f"ambient-select-{index}", key) for index, key in group.items())
    controls.extend(['</div><div id="ambient-presets"><span id="ambient-presets-title"></span>', slots,
                     '<button id="ambient-store" data-action="ambient-store"></button></div>'])
    head, body = start.rsplit("</style>", 1)
    return head + "\n".join(styles) + "\n</style>" + body + "".join(controls) + end


def sound_program(program, count):
    controller = (ASSETS / "environment-presets.lua").read_text(encoding="utf8")
    marker = "local function displaySelection(showAccess)"
    program = replace_once(program, marker, marker + '''
    for index, sound in ipairs(sounds) do
        local key = "ambient-select-" .. sound[1]
        self:ui_class(key, "selected", selected == index)
        self:ui_class(key, "playing", not state[index].muted and accessFor(index) == "open")
    end''')
    start, tail = program.split("local function displayPage(direction)")
    _, end = tail.split("function init()", 1)
    program = start + '''local function displayPage()
    local function title(key, en, hans, hant)
        self:ui_text("sounds-" .. key, roomLocale == 3 and hans or roomLocale == 4 and hant or en)
    end
    title("noise", "Noise", "背景声", "背景聲")
    title("water", "Water", "雨与水", "雨與水")
    title("field", "Outdoors", "自然", "自然")
    title("daily", "Daily life", "生活", "生活")
    for index, sound in ipairs(sounds) do
        local kind = accessFor(index)
        local key = "ambient-select-" .. sound[1]
        self:ui_visible(key, kind ~= "expired")
        self:ui_class(key, "locked", kind ~= "open")
        self:ui_text(key .. "-name", sceneName(sound[4]))
    end
end

function init()''' + end
    program = replace_once(program, 'local selected, page, pageSize = 1, 1, 7', 'local selected = 1')
    marker = "local scenery_catalog\n"
    program = replace_once(program, marker, marker + controller + "\nlocal presets\n")
    marker = '    scenery_catalog = new_room_window_catalog(self, "room-window-selection", scenery_options)'
    program = replace_once(program, marker, marker + f'''
    presets = newEnvironmentPresets(self, {count}, scenery_catalog, access, sounds, state, indexes,
        function() return roomLocale end, apply, function()
            confirmPurchase = false
            displayPage()
            displaySelection(true)
        end)''')
    program = replace_once(program, '    normal_ambient_update(dt)', '''    normal_ambient_update(dt)
    if open then
        local changed = self:pressed("ambient-mute") or self:pressed("ambient-loud")
            or self:pressed("ambient-quiet") or self:pressed("window-time-switch")
            or self:pressed("ambient-city-combined") or self:pressed("ambient-purchase-confirm")
            or self:pressed("room-cycle-window-menu") or self:pressed("room-cycle-window-view")
        for action in pairs(scenery_actions) do
            if self:pressed(action) then changed = true; break end
        end
        presets(self:pressed("ambient-toggle") or index ~= window_menu_language, changed)
    end''')
    program = replace_once(program, 'self:ui_text(action, hint and (name .. " (" .. hint .. ")") or name)',
                           '''self:ui_text(action .. "-name", name)
            if self:pressed(action) then
                self:ui_text("ambient-status", hint and (name .. " · " .. hint) or name)
            end''')
    labels = {"Hide window view": "隐藏窗景", "Show window view": "显示窗景",
              "Turn off environment": "关闭环境", "Turn on environment": "开启环境",
              "Window setting could not be saved": "窗景保存失败",
              "Ambient sound settings could not be saved": "环境声保存失败",
              "Purchase could not be saved": "购买记录保存失败"}
    for en, zh in labels.items():
        program = program.replace(f'"{en}"', f'((roomLocale == 3 or roomLocale == 4) and "{zh}" or "{en}")')
    return program


def sky(program):
    # The window controller may update the same slot after this script has run.
    marker = 'if selected_by_window then apply_sky(stored_sky("room-sky") or sequence[1]) end'
    return replace_once(program, marker, 'apply_sky(stored_sky("room-sky") or sequence[1])')


def startup(program):
    marker = 'local state\n'
    program = replace_once(program, marker, marker + '''
local function message(english, hans, hant)
    local language = self:read_save("room-language")
    local index = type(language) == "table" and language[2] or 3
    return index == 3 and hans or index == 4 and hant or english
end
''')
    for en, hans, hant in [
        ("Loading cancelled. Press Enter to retry.", "已取消加载，按回车键重试。", "已取消載入，按確認鍵重試。"),
        ("Loading room. Press Backspace to cancel.", "正在加载房间，按退格键取消。", "正在載入房間，按退格鍵取消。"),
        (" Press Enter to retry.", " 按回车键重试。", " 按確認鍵重試。"),
    ]:
        expression = f'message("{en}", "{hans}", "{hant}")'
        program = replace_once(program, f'"{en}"', expression)
        if en.startswith("Loading room"):
            program = replace_once(program, "    self:preload_level(room)",
                                   f'    self:ui_text("transition-status", {expression})\n    self:preload_level(room)')
    return program


def story(program):
    marker = 'opening_labels["skip"]='
    return replace_once(program, marker, '''for _, key in ipairs({"auto-label", "auto-active"}) do
    opening_labels[key].ZhHans, opening_labels[key].ZhHant = "自动", "自動"
end
''' + marker)


def stage(room, assets, output):
    data = json.loads((ASSETS / "environment-icons.json").read_bytes())
    keys = set(data["views"]) | {data["lock"]}
    for group in data["sounds"].values():
        keys.update(group.values())
    declarations = sprites(assets, room / "assets/private-source-atlas-0.png", keys)
    config = json.loads((room / "project.azureproject").read_bytes())
    actions = config["runtime"]["input"]
    for key in ["ambient-store", *(f"ambient-preset-{i}" for i in range(1, data["presetCount"] + 1))]:
        if key in actions:
            raise ValueError(f"Duplicate environment action {key}")
        actions[key] = []
    face = next(line for line in (room / "assets/timer.rml").read_text(encoding="utf8").splitlines()
                if line.startswith("@font-face") and "ui-fallback.otf" in line)
    files = {
        "documentSHA256": ("timer.rml", lambda s: menu(s, data, declarations)),
        "ambientScriptSHA256": ("ambient.lua", lambda s: sound_program(s, data["presetCount"])),
        "windowScriptSHA256": ("window-time.lua", sky),
        "scriptSHA256": ("pomodoro.lua", story),
        "startupScriptSHA256": ("startup-flow.lua", startup),
        "startupDocumentSHA256": ("startup-flow.rml", lambda s: replace_once(
            replace_once(s, "body {", face + "\nbody {"), "Loading room. Press Backspace to cancel.", "")),
    }
    with room_copy(room, output) as project:
        if (room / "window-catalog-assembly.json").is_file():
            shutil.copyfile(room / "window-catalog-assembly.json", project / "window-catalog-assembly.json")
        entry = project / "project.azureproject"
        before = digest(entry)
        write(entry, config)
        changes = {"projectSHA256": (before, digest(entry))}
        for field, (name, transform) in files.items():
            path = project / "assets" / name
            if path.stat().st_nlink != 1:
                raise ValueError(f"Expected independent UI asset {name}")
            before = digest(path)
            path.write_text(transform(path.read_text(encoding="utf8")), encoding="utf8", newline="\n")
            changes[field] = before, digest(path)
        update_ui_receipts(project, **changes)
        write(project / "environment-grid-receipt.json",
              {"schemaVersion": 1, "regions": len(keys), "changes": changes})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    stage(args.room, args.assets, args.output)

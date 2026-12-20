"""Select verified mug materials on an optional private day-one room copy."""

from copy import deepcopy
from pathlib import Path
from uuid import UUID

from .room_desk_book import local_input, replace_once
from .room_language import FIELDS, ui_strings
from .room_parity_audit import checked, load, require
from .story_chapters import lua_value

DESK = "exchange-node-17948423897005101-286"
HELD = "exchange-node-17948423897005445-329"
MAKER = "exchange-node-17948423897005536-341"
PLAIN = {DESK: "room-plain-mug-desk", HELD: "room-plain-mug-held"}
BUTTON = "picture-book-mug"
MATERIAL = "a414db38-43cb-524b-a3c7-d7b188c175a7"
BASE = "8d0f5607-a6fc-bed4-2a50-131851b232f5"
SLOT = "name:unity-slot-0"
SKINS = {
    MATERIAL: ("captured-surfaces-night", "3fcbf4cb675316240a41bfb6f2a0c8b2", "t_cup_kumares.png",
               "3e04f1af0bebe4418fd689b0cf4d650bb2586ba954ec58f7103a7c0a58c5d476"),
    BASE: ("room-surfaces", "08b57d3952a6d1445b51cbe346d75f85", "t_cup_1.png",
           "d433d6ba927d7503381e800380d9cd81e9044cddf257b51145e4aae9a4629ecc"),
}


def check_materials(original: Path, assets: Path):
    """Use the desk and held prop's own surface and the bundled default cup surface."""
    variants = []
    for key, (folder, texture, image, digest) in SKINS.items():
        for name, identity in ((key.replace("-", "") + ".azurematerial", key),
                               (texture + ".png", str(UUID(texture)))):
            sidecar = load(local_input(assets, folder + "/" + name + ".azmeta"))
            require(sidecar["id"] == identity, "Cup identity changed")
        checked(local_input(original, "Assets/Texture2D/" + image), digest)
        checked(local_input(assets, folder + "/" + texture + ".png"), digest)
        document = load(local_input(assets, folder + "/" + key.replace("-", "") + ".azurematerial"))
        require(document["textures"] == {"albedo": {"asset": str(UUID(texture)), "usage": "albedo"}},
                "Unexpected mug binding")
        variants.append({k: v for k, v in document.items() if k != "textures"})
    require(variants[0] == variants[1], "Mug material differs beyond the albedo")


def cup_labels(rows):
    names = {"cup": "ui_decoration_mugcup", "on": "ui_global_on", "off": "ui_global_off"}
    data = ui_strings(rows, names.values())
    return {k: [data[v][field] for field in FIELDS] for k, v in names.items()}


def cup_nodes(level):
    scene = deepcopy(level)
    nodes = {n["id"]: n for n in scene["nodes"]}
    require(len(nodes) == len(scene["nodes"]) and nodes[MAKER]["materialSlots"] == {SLOT: BASE},
            "Expected the default coffee machine cup")
    for key, instance in PLAIN.items():
        node = nodes[key]
        require(instance not in nodes and node["name"] == "m_Cup" and node["materialSlots"] == {SLOT: MATERIAL}
                and ("azure.animator" in node["components"]) == (key == HELD)
                and node["components"]["azure.renderable"]["data"]["visible"] is (key == DESK),
                "Unexpected desk or held cup")
        clone = deepcopy(node)
        clone["id"] = instance
        clone["materialSlots"] = {SLOT: BASE}
        clone["components"]["azure.renderable"]["data"]["visible"] = False
        scene["nodes"].append(clone)
    return scene


CONTROL = '''local pictureCup
local function cupVariant(id)
    return pictureCup and pictureCup:variant(id) or id
end

local function new_picture_cup(host, language, labels, alternates)
    local cup, plain = {}, false
    local slot = "room-mug-cup"
    local pairsById = {}
    for id, alt in pairs(alternates) do
        pairsById[id] = {assert(host:find(id)), assert(host:find(alt))}
    end

    function cup:variant(id)
        return plain and alternates[id] or id
    end

    function cup:show(selected)
        if plain == (not selected) then return end
        for _, pair in pairs(pairsById) do
            local previous, nextCup = pair[plain and 2 or 1], pair[plain and 1 or 2]
            local visible = previous:get("azure.renderable", "visible")
            previous:set("azure.renderable", "visible", false)
            nextCup:set("azure.renderable", "visible", visible)
        end
        plain = not selected
    end

    local function choice()
        local read = pictureRoster(host)
        if not read or not read["special_bearsrestaurant_scenario_002"] then return nil end
        local saved = host:read_save(slot)
        if saved == nil then return false end
        if type(saved) ~= "table" or #saved ~= 2 or saved[1] ~= 1 then return nil end
        if saved[2] == 1004001 then return true end
        if saved[2] == 0 then return false end
    end

    function cup:refresh()
        local current = choice()
        self:show(current == true)
        host:ui_visible("picture-book-mug", current ~= nil)
        if current ~= nil then
            host:ui_text("picture-book-mug", (current and "✓ " or "○ ") .. language:text(labels.cup)
                .. "  ·  " .. language:text(current and labels.off or labels.on))
        end
    end

    function cup:update()
        if not host:pressed("picture-book-mug") then return end
        local current = choice()
        if current ~= nil then
            host:try_write_save(slot, {1, current and 0 or 1004001})
            self:refresh()
        end
    end

    cup:refresh()
    return cup
end'''

CUE = '''    function driver:effect(row, delay)
        if row.command == "ChangeLayout" and row.arguments[1] == "BearsRestaurantMugCup_1" then
            pictureCup:show(row.arguments[2] == "1")
        end
        return presentation:effect(row, delay)
    end'''


def mount_cup(entry, level, document, script, weather, labels):
    """Reuse the registered source geometry and materials. Do not duplicate the media."""
    require(BUTTON not in entry["runtime"]["input"] and BUTTON not in script and BUTTON not in document
            and set(labels) == {"cup", "on", "off"} and all(len(row) == len(FIELDS) for row in labels.values()),
            "Unexpected mug option")
    scene = cup_nodes(level)
    project = deepcopy(entry)
    project["runtime"]["input"][BUTTON] = []
    anchor = '<button id="picture-book-activity"'
    document = replace_once(document, anchor,
                            '<button id="picture-book-mug" data-action="picture-book-mug" style="display: none;"></button>' + anchor)
    document = replace_once(document, "#picture-book-activity, #picture-book-ending {",
                            "#picture-book-mug, #picture-book-activity, #picture-book-ending {")
    document = replace_once(document, "#picture-book-activity:hover,",
                            "#picture-book-mug:hover, #picture-book-mug:focus, #picture-book-activity:hover,")
    original = 'self:find("' + DESK + '"):get("azure.renderable", "visible")'
    weather = replace_once(weather, original, "(" + original + " or " + original.replace(DESK, PLAIN[DESK]) + ")")

    def sub(before, after):
        nonlocal script
        script = replace_once(script, before, after)

    anchor = "local function pictureStoryState(host, playing)"
    sub(anchor, CONTROL + "\n\n" + anchor)
    sub("    function driver:effect(row, delay) return presentation:effect(row, delay) end", CUE)
    anchor = "function new_room_book_menu(host, books, language, labels)"
    sub(anchor, anchor + "\n    pictureCup = new_picture_cup(host, language, " + lua_value(labels) + ", " + lua_value(PLAIN) + ")")
    sub("        picture:refresh()\n        local available", "        picture:refresh()\n        pictureCup:refresh()\n        local available")
    sub("function menu:restorePicture() picture:refresh() end", "function menu:restorePicture() picture:refresh() pictureCup:refresh() end")
    sub("if changed then picture:refresh() end", "if changed then picture:refresh() pictureCup:refresh() end")
    sub("            picture:update()", "            picture:update()\n            pictureCup:update()")
    # The same motion, pulse and expression events drive both held variants. Only
    # the selected one receives visibility changes. The machine has its own cup.
    anchor = '"' + HELD + '","exchange-node-17948423897004690-226"'
    require(script.count(anchor) == 2, "Unknown held prop tracks")
    script = script.replace(anchor, '"' + PLAIN[HELD] + '",' + anchor)
    seated = anchor.replace('","', '", "')
    sub(seated, '"' + PLAIN[HELD] + '", ' + seated)
    for spaces in ('', ' '):
        for enable in ("true", "false"):
            key = 'object(id):set("azure.renderable",' + spaces + '"visible",' + spaces + enable + ')'
            sub(key, key.replace("object(id)", "object(cupVariant(id))"))
    for key, name, shown in ((HELD, "handCup", "false"), (DESK, "deskCup", "true")):
        sub('    local ' + name + ' = assert(host:find("' + key + '"))\n', "")
        key_set = ':set("azure.renderable", "visible", ' + shown + ')'
        sub(name + key_set, 'assert(host:find(cupVariant("' + key + '")))' + key_set)
    require(len(script.encode("utf8")) <= 1024**2, "Mug route exceeds script budget")
    return project, scene, document, script, weather

"""Mount the optional desk picture book independently from the animated story prop."""

from copy import deepcopy
import json
from pathlib import Path
import struct

from tools.npr_room.room_language import FIELDS, ui_strings
from tools.npr_room.room_parity_audit import checked, require
from tools.npr_room.story_chapters import lua_value

GROUP = "special_bearsrestaurant_scenario_001"
NODE = "room-decoration-picture-book"
PROP = "captured-prop-305720f7f3815181814c53b121e1cf84"
MODEL = "m_kumares_book"
BUTTONS = ("picture-book-on", "picture-book-off")
SOURCES = {
    "cloudy": ("c27bb770fa6e5d72a090ab4cd7403c56", "1c3e625bb0fafb9b4aa9d57cef46af3c3f6da65438533521c74f5cf5a9e858cf",
               "da8f4fcfccc40cc82e927f025e2f0a86c5b3e4c1d3cfe745784e57040e4f065e"),
    "night": ("214747f088555d1382210b90ddbc6415", "2be6fe1f5a2f430e4ecfb854177f4756db3c821a197dbef9bc402c6971861339",
              "2f2adef5a73768c834323eb066d6ea425ac2fe09705e2cf53939c830a6833eb2"),
}
GEOMETRY = "bd8c31bff3434ae83504ba656fd8d59e13eaff648b4a8770adea40fcfd1e3e59"
LABELS = dict(category="ui_decoration_picturebook", locked="ui_decoration_locked_contents",
              on="ui_global_on", off="ui_global_off")


def local_input(root, name):
    relative = Path(name)
    require(root.is_absolute() and relative.parts and not relative.anchor
            and ".." not in relative.parts and ":" not in str(relative), "Invalid desk book input")
    path = root / relative
    require(path.is_absolute() and path.resolve(strict=True) == path and path.is_file()
            and path.is_relative_to(root) and ".." not in path.parts, "Redirected desk book input")
    return path


def source_model(assets):
    """Verify both installed takes, including the motion that can be dropped for the static decoration."""
    documents = []
    for phase, (name, digest, motion) in SOURCES.items():
        path = f"captured-props-{phase}/{name}.gltf"
        level = json.loads(local_input(assets, f"room-captured-{phase}.azurelevel").read_bytes())
        node, = [item for item in level["nodes"] if item["id"] == PROP]
        resource, = [item for item in level["resources"] if item["id"] == PROP]
        require(node["resourceId"] == PROP and node["name"] == MODEL and "parentId" not in node
                and set(node["components"]) == {"azure.animator"} and resource["asset"] == "assets:/" + path,
                "Captured desk prop identity or pose drift")
        model = local_input(assets, path)
        checked(model, digest)
        doc = json.loads(model.read_bytes())
        geometry, animation = doc["buffers"]
        checked(local_input(model.parent, geometry["uri"]), GEOMETRY)
        keyframes = local_input(model.parent, animation["uri"])
        checked(keyframes, motion)
        track, = doc["animations"]
        channel, = track["channels"]
        sampler, = track["samplers"]
        data = doc["accessors"][sampler["output"]]
        view = doc["bufferViews"][data["bufferView"]]
        require(channel == {"sampler": 0, "target": {"node": 0, "path": "translation"}}
                and data["componentType"] == 5126 and data["count"] == 12 and data["type"] == "VEC3"
                and view["buffer"] == 1 and view["byteLength"] == 144 and "byteStride" not in view
                and doc["nodes"][0]["translation"] == [0, 0, 0], "Animated desk book requires a motion controller")
        offset = data.get("byteOffset", 0) + view.get("byteOffset", 0)
        require(not any(struct.unpack_from("<36f", keyframes.read_bytes(), offset)), "Desk translation changes")
        documents.append((resource["asset"], doc))
    (asset, cloudy), (_, night) = documents
    require(all(cloudy[k] == night[k] for k in ("nodes", "meshes", "scenes", "scene", "skins", "materials",
                                                "images", "textures", "animations", "bufferViews"))
            and cloudy["accessors"][:9] == night["accessors"][:9], "Desk book differs between source takes")
    return asset


def menu_labels(rows):
    entries = ui_strings(rows, LABELS.values())
    return {key: [entries[source][lang] for lang in FIELDS] for key, source in LABELS.items()}


def replace_once(text, old, new):
    require(text.count(old) == 1, "Unexpected book menu layout: " + old[:48])
    return text.replace(old, new)


STYLE = """
#picture-book-category { margin-top: 1vh; }
#picture-book-controls button { min-width: 6vh; padding: .5vh; margin-right: .4vh; background-color: #3c304d; tab-index: auto; }
#picture-book-controls button:hover, #picture-book-controls button:focus { background-color: #775881; }
"""
CHOICES = ('<div id="picture-book-category"></div><div id="picture-book-locked"></div>'
           '<div id="picture-book-controls" style="display: none;">'
           '<button id="picture-book-on" data-action="picture-book-on"></button>'
           '<button id="picture-book-off" data-action="picture-book-off"></button></div>')

CONTROL = '''local function new_room_picture_book(host, language, labels)
    local node = assert(host:find("room-decoration-picture-book"))
    local prop = {}
    local slot = "room-picture-book"
    local identity = 5001000

    local function unlocked()
        local progress = host:read_save("room-unlocks")
        if type(progress) ~= "table" or progress[1] ~= 1 or type(progress[2]) ~= "table" then
            return false
        end
        local seen = {}
        for _, group in ipairs(progress[2]) do
            if type(group) ~= "string" or group == "" or seen[group] then return false end
            seen[group] = true
        end
        return seen["special_bearsrestaurant_scenario_001"] == true
    end

    local function choice()
        if not unlocked() then return nil end
        local data = host:read_save(slot)
        if data == nil then return false end
        if type(data) ~= "table" or #data ~= 2 or data[1] ~= 1 then return nil end
        if data[2] == identity then return true end
        if data[2] == 0 then return false end
    end

    local function apply(value)
        node:set("azure.renderable", "visible", value == true)
    end

    function prop:refresh()
        local active = choice()
        apply(active)
        host:ui_text("picture-book-category", language:text(labels.category))
        host:ui_text("picture-book-locked", language:text(labels.locked))
        host:ui_visible("picture-book-locked", active == nil)
        host:ui_visible("picture-book-controls", active ~= nil)
        host:ui_text("picture-book-on", (active == true and "✓ " or "") .. language:text(labels.on))
        host:ui_text("picture-book-off", (active == false and "✓ " or "") .. language:text(labels.off))
    end

    function prop:update()
        local enable, disable = host:pressed("picture-book-on"), host:pressed("picture-book-off")
        if not enable and not disable then return end
        local active = choice()
        if active ~= nil and not (enable and disable) and active ~= enable then
            if host:try_write_save(slot, {1, enable and identity or 0}) then apply(enable) end
        end
        self:refresh()
    end

    apply(choice())
    return prop
end'''


def mount(project, level, document, script, labels):
    """Produce an in-memory private project overlay. Never mutate the approved delivery or any profile."""
    require(set(labels) == set(LABELS) and all(isinstance(row, list) and len(row) == len(FIELDS)
            and all(type(value) is str and value for value in row) for row in labels.values()), "Book menu locale data")
    require(all(key not in document and key not in script for key in BUTTONS)
            and "new_room_picture_book" not in script, "Book controls already mounted")
    require(all(NODE not in (item.get("id"), item.get("resourceId")) for item in level["nodes"] + level["resources"])
            and sum(n["id"] == "room-source-bears-book" for n in level["nodes"]) == 1, "Expected the original story prop")
    entry, scene = deepcopy(project), deepcopy(level)
    inputs = entry["runtime"]["input"]
    require("books-open" in inputs and not inputs.keys() & set(BUTTONS), "Book actions absent or duplicate")
    for key in BUTTONS:
        inputs[key] = []
    asset = "assets:/captured-props-cloudy/" + SOURCES["cloudy"][0] + ".gltf"
    scene["resources"].append(dict(id=NODE, asset=asset))
    scene["nodes"].append(dict(id=NODE, resourceId=NODE, name="Desk picture book",
                               components={"azure.renderable": dict(type="azure.renderable", version=1,
                                                                    data={"visible": False})}))
    anchor = "#books-options button { min-width:"
    document = replace_once(document, anchor, STYLE + anchor)
    end = 'data-action="book-layout-5">5</button></div>'
    document = replace_once(document, end + "</div>", end + CHOICES + "</div>")
    start = "function new_room_book_menu(host, books, language, labels)"
    script = replace_once(script, start, CONTROL + "\n\n" + start
                          + "\n    local picture = new_room_picture_book(host, language, " + lua_value(labels) + ")")
    anchor = "        local available = books:canChoose()"
    script = replace_once(script, anchor, "        picture:refresh()\n" + anchor)
    anchor = "        if open then\n            for i = 1, 5 do"
    script = replace_once(script, anchor, "        if open then\n            if changed then picture:refresh() end\n"
                          "            picture:update()\n            for i = 1, 5 do")
    require(len(script.encode("utf8")) <= 1024 * 1024, "Timer script exceeds the runtime budget")
    return entry, scene, document, script

"""Bind a Room scene catalogue to source unlock rules, its menu and the sky selector."""

from html import escape
import json

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once
from tools.npr_room.room_window_access import CLOSE, install_navigation, install_viewport
from tools.npr_room.story_chapters import lua_value


SKIES = {11: "Day", 12: "Sunset", 13: "Night", 14: "Cloudy"}
CITY = "window-city-8472"


def window_rules(names, catalogue):
    if set(names) != set(range(29)):
        raise ValueError("Expected each of the 29 source window scene IDs")
    rules = {}
    for case, name in sorted(names.items()):
        row = catalogue[name]
        policy = row["policy"]
        if policy == "always":
            argument = 0
        elif policy == "scenario":
            argument = row["scenario"]
        elif policy == "purchase":
            argument = row["cost"]
        else:
            raise ValueError(f"Unexpected source window availability: {name}")
        rules[f"reference-window-{case}"] = [policy, argument, row.get("expires", ""), name]
    return rules


def install_access_rules(source, matches, rules):
    key = "local scenery_actions = "
    rest = source.splitlines()
    row, = [index for index, line in enumerate(rest) if line.startswith(key)]
    old_options = row + 1
    if not rest[old_options].startswith("local scenery_options = "):
        raise ValueError("Expected the accumulated Room window manifest")
    options = [{"id": "room-default", "nodes": []}, *(
        {"id": view["id"], "nodes": view["nodes"]} for view in matches)]
    actions = {"room-select-window-" + row["id"]: row["id"] for row in matches}
    rest[row] = ("local source_window_rules = "+lua_value(rules)+"\n"
                 "local window_list_open = false\n"+key+lua_value(actions))
    rest[old_options] = "local scenery_options = " + lua_value(options)
    source = "\n".join(rest) + "\n"
    source = replace_once(source, 'scenery_catalog:active() == "room-default" and cityWindow:active()',
                          'scenery_catalog:active() == "reference-window-20"\n'
                          '                or (scenery_catalog:active() == "room-default" and cityWindow:active())')
    source = replace_once(source, '    scenery_catalog = new_room_window_catalog(self, "room-window-selection", scenery_options)',
                          '''    for id, rule in pairs(source_window_rules) do environment_access[id] = rule end
    for _, option in ipairs(scenery_options) do
        local id = option.id
        if source_window_rules[id] then option.available = function() return access:state(id) == "open" end end
    end
    access:refresh()
    scenery_catalog = new_room_window_catalog(self, "room-window-selection", scenery_options)''')
    source = replace_once(source, "    normal_ambient_update(dt)\n",
                          '''    normal_ambient_update(dt)
    if self:pressed("room-window-options-toggle") then
        window_list_open = not window_list_open
        self:ui_visible("room-window-options", window_list_open)
    end
    local refresh_window_menu = self:pressed("room-window-options-toggle")
        or self:pressed("room-cycle-window-view") or self:pressed("room-cycle-window-menu")
    if not refresh_window_menu then
        for action in pairs(scenery_actions) do
            if self:pressed(action) then refresh_window_menu = true; break end
        end
    end
    if refresh_window_menu then access:refresh() end
    if window_list_open and refresh_window_menu then
        for action, id in pairs(scenery_actions) do
            local status, hint = access:state(id)
            self:ui_visible(action, status ~= "expired")
            local name = source_window_rules[id][4]
            self:ui_text(action, hint and (name .. " (" .. hint .. ")") or name)
        end
    end
''')
    return source, actions


def select_background(script, rules):
    phases = {f"reference-window-{case}": phase for case, phase in SKIES.items()}
    gates = {key: rules[key][1] for key in phases if rules[key][0] == "scenario"}
    return (script.rstrip()+"\n\nlocal selection_sky = "+lua_value(phases)+
            "\nlocal sky_story_gate = "+lua_value(gates)+'''
local base_sky_init, base_sky_update = init, update
local selected_by_window

local function stored_sky(slot)
    local saved = self:read_save(slot)
    if type(saved) == "table" and saved[1] == 1 then return saved[2] end
end

local function apply_sky(name)
    for index, value in ipairs(sequence) do
        if value == name and selected ~= index then selectSky(index); return end
    end
end

local function window_sky()
    local id = stored_sky("room-window-selection")
    local scenario = sky_story_gate[id]
    if not scenario then return selection_sky[id] end
    local unlocks = self:read_save("room-unlocks")
    if type(unlocks) ~= "table" or unlocks[1] ~= 1 or type(unlocks[2]) ~= "table" then return end
    for _, completed in ipairs(unlocks[2]) do
        if completed == scenario then return selection_sky[id] end
    end
end

function init()
    base_sky_init()
    selected_by_window = window_sky()
    if selected_by_window then apply_sky(selected_by_window) end
end

function update(dt)
    local desired = window_sky()
    if desired then
        apply_sky(desired)
    else
        if selected_by_window then apply_sky(stored_sky("room-sky") or sequence[1]) end
        base_sky_update(dt)
    end
    selected_by_window = desired
end
''')


def install(room, names, unlocks):
    receipt=room/"window-catalog-assembly.json"
    document=json.loads(receipt.read_bytes())
    views=document["views"]
    existing={row["case"] for row in views}
    if existing != set(range(29)) - (SKIES.keys() | {20}):
        raise ValueError("Expected the complete set of baked Room window scenes")
    views.extend({"case":case,"id":f"reference-window-{case}","nodes":[],"skyPhase":phase}
                 for case,phase in SKIES.items())
    views.append({"case":20,"id":"reference-window-20","nodes":[CITY]})
    views.sort(key=lambda row:row["case"])
    rules=window_rules(names,unlocks)
    assets=room/"assets"
    script_path=assets/"ambient.lua"
    new_source, actions=install_access_rules(script_path.read_text(encoding="utf-8"),views,rules)
    script_path.write_text(install_navigation(new_source),encoding="utf-8",newline="\n")
    sky_path=assets/"window-time.lua"
    sky_path.write_text(select_background(sky_path.read_text(encoding="utf-8"), rules),encoding="utf-8",newline="\n")
    project_path=room/"project.azureproject"
    project=json.loads(project_path.read_bytes())
    deck=project["runtime"]["input"]
    for action in (*actions,"room-window-options-toggle",CLOSE):
        deck.setdefault(action,[])
    write(project_path,project)
    markup=assets/"timer.rml"
    ui=markup.read_text(encoding="utf-8")
    tag='<button id="room-cycle-window-menu" data-action="room-cycle-window-menu">Window view</button>'
    buttons="\n".join(f'<button id="{action}" data-action="{action}">{escape(rules[view][3])}</button>'
                      for action,view in actions.items())
    menu='''<button id="room-window-options-toggle" data-action="room-window-options-toggle">Window options</button>
<div id="room-window-options" style="display: none; position: absolute; right: 255dp; bottom: 0; width: 240dp; max-height: 380dp; overflow-y: auto; padding: 8dp; background-color: #19232c;">
'''+buttons+"\n</div>"
    markup.write_text(install_viewport(replace_once(ui,tag,tag+"\n"+menu)),encoding="utf-8",newline="\n")
    document["sourceRules"]=rules
    document["directActions"]=actions
    document["projectSHA256"]=digest(project_path)
    document["scriptSHA256"]=digest(script_path)
    document["skyScriptSHA256"]=digest(sky_path)
    document["menuSHA256"]=digest(markup)
    write(receipt,document)
    return document

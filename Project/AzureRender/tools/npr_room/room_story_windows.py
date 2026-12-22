"""Install temporary main-story window cues in a private room project."""

from copy import deepcopy
import hashlib

from .room_desk_book import replace_once
from .room_parity_audit import require
from .story_chapters import lua_value

AMBIENT = "assets/ambient.lua"
AMBIENT_SHA = "55f6465b949cb87080fc37abd47262392a4180e16c95e0d0e886f8198853d2fe"
PHASES = {name: "source-weather-" + name.lower() for name in ("Day", "Sunset", "Night", "Cloudy")}
CITY = "window-city-8472"

EFFECT = '''function new_story_window(host)
    -- Use the very same project bindings as the interactive window catalogue.
    @OPTIONS@
    local effect, skies, scenery, restore = {}, {}, {}, {}
    for name, id in pairs(@SKIES@) do skies[name] = assert(host:find(id)) end
    for _, option in ipairs(scenery_options) do
        local rule = source_window_rules[option.id]
        if rule then
            scenery[rule[4]] = { nodes=option.nodes, tracks=sampledWindowTracks[option.id] or {} }
        end
    end

    local active
    local function apply(name)
        if name == active then return end
        if active then skies[active]:set("azure.task-state", "started", false) end
        active = name
        if active then skies[active]:set("azure.task-state", "started", true) end
    end

    local function change(id, kind, key, value)
        local node = assert(host:find(id))
        local previous = node:get(kind, key)
        if previous == value then return end
        restore[#restore + 1] = {node, kind, key, previous}
        node:set(kind, key, value)
    end

    local function present(option, enabled)
        for _, id in ipairs(option.nodes) do
            change(id, "azure.renderable", "visible", enabled)
        end
        for _, id in ipairs(option.tracks) do
            change(id, "azure.animator", "state", enabled and "play" or "park")
        end
    end

    local city = assert(host:find("@CITY@"))
    local windowStarted = false
    function effect:effect(row)
        if row.command ~= "ChangeWindowView" then return end
        local name, enabled = row.arguments[1], row.arguments[2] == "1"
        -- ScenarioReader clears the player's non-weather scenery once before
        -- applying the chapter's first batch of window commands.
        if not windowStarted then
            windowStarted = true
            city:set("azure.task-state", "started", true)
            for _, option in pairs(scenery) do present(option, false) end
        end
        if skies[name] then
            if enabled then apply(name) end
        else
            present(assert(scenery[name]), enabled)
        end
    end

    function effect:finish()
        apply(nil)
        for i = #restore, 1, -1 do
            local row = restore[i]
            row[1]:set(row[2], row[3], row[4])
            restore[i] = nil
        end
        if windowStarted then city:set("azure.task-state", "started", false) end
        windowStarted = false
    end

    function effect:begin() self:finish() end
    function effect:update() end
    return effect
end
'''

RECEIVER = '''local storyPhases = {}
local function storyPhase()
    if #storyPhases == 0 then
        local nodes = @SKIES@
        for i, name in ipairs(sequence) do storyPhases[i] = assert(self:find(nodes[name])) end
    end
    for i, phase in ipairs(storyPhases) do
        if phase:get("azure.task-state", "started") then return sequence[i] end
    end
end
'''


def catalogue(source):
    """Bind to the sealed room's data declarations, never to the player's saved selections."""
    require(hashlib.sha256(source.encode("utf-8")).hexdigest() == AMBIENT_SHA, "Unverified window catalogue")
    entries = []
    for name in ("scenery_options", "source_window_rules", "sampledWindowTracks"):
        rows = [s for s in source.splitlines() if s.startswith("local " + name + " = {") and s.endswith("}")]
        require(len(rows) == 1, "Missing or ambiguous window rules")
        entries.extend(rows)
    return "\n    ".join(entries)


def scope_city(program):
    """Only one of the menu and the story can drive the shared city renderer."""
    anchor = "local function sync_city_visibility()\n    if cityWindow then\n        local node = assert(self:find(city_window_node))"
    require(program.count(f'local city_window_node = "{CITY}"') == 1 and program.count(anchor) == 1
            and "if node:get(\"azure.task-state\", \"started\") then return end" not in program, "Unexpected city binding")
    return program.replace(anchor, anchor + '\n        if node:get("azure.task-state", "started") then return end')


def mount_windows(level, timer, weather, ambient):
    """Route script-local cues through existing phase entities and the weather controller."""
    require("function new_story_window(" not in timer and "local function storyPhase(" not in weather,
            "Story window effects already present")
    level = deepcopy(level)
    for identity in (*PHASES.values(), CITY):
        targets = [node for node in level["nodes"] if node["id"] == identity]
        require(len(targets) == 1, "Expected one window control node for " + identity)
        components = targets[0]["components"]
        require("azure.renderable" in components and "azure.task-state" not in components,
                "Missing weather renderer or occupied weather signal")
        components["azure.task-state"] = dict(type="azure.task-state", version=1, data=dict(
            started=False, collected=0, doorOpened=False, completed=False))
    bindings = lua_value(PHASES)
    factory = EFFECT.replace("@OPTIONS@", catalogue(ambient)).replace("@SKIES@", bindings).replace("@CITY@", CITY)
    entry = "function new_story_room(host,"
    timer = replace_once(timer, entry, factory + "\n" + entry)
    effects = "local effects = {...}"
    timer = replace_once(timer, effects, effects + """
if chapters == room_story_chapters then effects[#effects + 1] = new_story_window(host) end""")
    require(len(timer.encode("utf-8")) <= 1024**2, "Story windows exceed Lua source limit")

    anchor = "local function window_sky()"
    weather = replace_once(weather, anchor, RECEIVER.replace("@SKIES@", bindings) + "\n" + anchor)
    desired = "    local desired = window_sky()"
    weather = replace_once(weather, desired, """    local cue = storyPhase()
    if cue then apply_sky(cue); return end
""" + desired)
    return level, timer, weather

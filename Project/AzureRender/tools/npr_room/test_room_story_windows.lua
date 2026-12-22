-- Two real project scripts share only the simulated components below.
do
    local data, entities, writes = {}, {}, 0
    local saves = {["room-sky"]={1, "Day"}}
    local book, press = false, false
    self = {}
    function self:find(id)
        if not entities[id] then
            data[id] = {}
            local node = {}
            function node:set(kind, key, value)
                assert(value ~= nil)
                data[id][kind .. "." .. key] = value
            end
            function node:get(kind, key)
                if id == "story-ambient-2063" and key == "started" then return book end
                local value = data[id][kind .. "." .. key]
                if value == nil then return key == "state" and "park" or false end
                return value
            end
            entities[id] = node
        end
        return entities[id]
    end
    function self:read_save(name) return saves[name] end
    function self:try_write_save() writes = writes + 1; return false end
    function self:pressed(name) return name == "window-time-switch" and press end
    function self:ui_text() end
    local effect = new_story_window(self)
    local function visual(mode)
        update(1/60)
        assert(sequence[selected] == mode)
        for name, id in pairs(sampledWeather) do
            assert(data[id]["azure.renderable.visible"] == (name == mode))
            assert(data[weatherPostProcess[name]]["azure.post-process.enabled"] == (name == mode))
            for _, light in ipairs(authoredLightGroups[name]) do
                assert(data[light]["azure.light-control.enabled"] == (name == mode))
            end
        end
    end
    local function change(name, enabled)
        effect:effect({command="ChangeWindowView", arguments={name, enabled and "1" or "0"}})
        effect:update(1/60)
    end
    init()
    visual("Day")
    local tracks = {LightRain="window-source-particle-9622-0", ThunderRain="window-source-particle-9602-0"}
    local function run()
        local count, switched, inactive, transient = 0, 0, 0, 0
        for _, chapter in ipairs(room_story_chapters) do
            effect:begin()
            local mode = "Day"
            for _, row in ipairs(chapter.commands) do
                effect:effect(row)
                if row.command == "ChangeWindowView" then
                    count = count + 1
                    local name = row.arguments[1]
                    if sampledWeather[name] then
                        if row.arguments[2] == "1" then mode = name; switched = switched + 1
                        else inactive = inactive + 1 end
                    else
                        transient = transient + 1
                        if tracks[name] then
                            assert(data[tracks[name]]["azure.renderable.visible"])
                            assert(data[tracks[name]]["azure.animator.state"] == "play")
                        end
                    end
                    visual(mode)
                end
            end
            effect:finish()
            visual("Day")
            for id, fields in pairs(data) do
                if id:match("^window%-source%-") then assert(not fields["azure.renderable.visible"]) end
            end
            for _, id in pairs(tracks) do assert(self:find(id):get("azure.animator", "state") == "park") end
        end
        assert(count == 49 and switched == 34 and inactive == 1 and transient == 14)
    end
    run()
    run()
    local node = self:find(tracks.LightRain)
    node:set("azure.renderable", "visible", true)
    node:set("azure.animator", "state", "play")
    change("LightRain", false)
    change("LightRain", true)
    change("LightRain", false)
    assert(not node:get("azure.renderable", "visible") and node:get("azure.animator", "state") == "park")
    effect:finish()
    assert(node:get("azure.renderable", "visible") and node:get("azure.animator", "state") == "play")
    local jellyfish = self:find("window-source-particle-9640-0")
    local city = self:find("window-city-8472")
    jellyfish:set("azure.renderable", "visible", true)
    effect:begin()
    effect:effect({command="PlayBGM"})
    assert(jellyfish:get("azure.renderable", "visible"))
    change("Night", true)
    assert(not jellyfish:get("azure.renderable", "visible"))
    assert(city:get("azure.task-state", "started"))
    assert(not node:get("azure.renderable", "visible") and node:get("azure.animator", "state") == "park")
    change("City", true)
    assert(city:get("azure.renderable", "visible"))
    change("LightRain", true)
    assert(city:get("azure.renderable", "visible") and node:get("azure.animator", "state") == "play")
    effect:finish()
    assert(not city:get("azure.renderable", "visible") and jellyfish:get("azure.renderable", "visible"))
    assert(not city:get("azure.task-state", "started"))
    assert(node:get("azure.renderable", "visible") and node:get("azure.animator", "state") == "play")
    saves["room-window-selection"] = {1, "reference-window-12"}
    visual("Sunset")
    press = true
    change("Night", true)
    visual("Night")
    change("Night", false)
    visual("Night")
    change("Cloudy", true)
    visual("Cloudy")
    book = true
    visual(expectPicture == false and "Cloudy" or "Night")
    book = false
    visual("Cloudy")
    effect:finish()
    effect:finish()
    press = false
    visual("Sunset")
    saves["room-window-selection"] = {1, "reference-window-13"}
    visual("Day")
    saves["room-unlocks"] = {1, {"main_01"}}
    visual("Night")
    change("Day", true)
    visual("Day")
    effect:begin()
    visual("Night")
    assert(saves["room-sky"][2] == "Day" and writes == 0)
end

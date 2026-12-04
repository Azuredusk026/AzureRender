
local function new_room_source_batch(host, chair, definitions)
    local handlers, waiting, objects = {}, nil, {}
    local function object(id)
        if not objects[id] then objects[id] = assert(host:find(id)) end
        return objects[id]
    end

    local function move(recipe)
        local now = chair:get("azure.animator", "state")
        chair:set("azure.animator", "state", now == recipe.state and recipe.restart or recipe.state)
    end

    for name, recipe in pairs(definitions.chair) do
        local action = recipe
        handlers[name] = function()
            waiting = nil
            if action.from and chair:get("azure.animator", "state") ~= action.from then
                waiting = action
                return "chair-pending"
            end
            move(action)
            return "chair"
        end
    end
    for name, recipe in pairs(definitions.sound) do
        local source, action = recipe.node, recipe.action
        handlers[name] = function()
            local emitter = object(source)
            if action == "stop" then
                emitter:audio_stop()
                return "audio-stop-queued"
            end
            if emitter:audio_playing() then return "already-playing" end
            return emitter:try_audio_play() and "audio-start-queued" or "audio-unavailable"
        end
    end
    for name, recipe in pairs(definitions.props) do
        local show, hide = recipe.show, recipe.hide
        handlers[name] = function()
            for _, id in ipairs(hide) do object(id):set("azure.renderable","visible",false) end
            for _, id in ipairs(show) do object(id):set("azure.renderable","visible",true) end
            return "prop-visibility"
        end
    end

    local function tick()
        if waiting and chair:get("azure.animator", "state") == waiting.from then
            local action = waiting
            waiting = nil
            move(action)
        end
    end
    local function dispatch(event)
        local handler = handlers[event[1]]
        if handler then return handler() end
    end
    local function cancelChair() waiting = nil end
    return {tick = tick, dispatch = dispatch, cancelChair = cancelChair}
end

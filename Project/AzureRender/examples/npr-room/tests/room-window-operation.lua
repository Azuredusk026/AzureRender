local tick, events = 0, {}
local function animator(state, label)
    local node = {state = state, writes = 0, expression = "", expressionWeight = 0.4}
    function node:has(kind) return kind == "azure.animator" end
    function node:get(kind, key)
        assert(self:has(kind))
        if key == "locomotion" then return false end
        assert(key == "state" or key == "expression" or key == "expressionWeight")
        return self[key]
    end
    function node:set(kind, key, value)
        assert(self:has(kind) and (key == "state" or key == "expression" or key == "expressionWeight"))
        self[key] = value
        if key == "state" then
            self.writes = self.writes + 1
            if label then events[#events + 1] = {tick, label, value} end
        end
    end
    return node
end

local actor, accessory = animator("idle"), animator("idle")
local sash, chair = animator("closed", "sash"), animator("parked", "chair")
accessory.expression = "previous-expression"
local binding = room_character_binding()
assert(#binding.actors == 1 and binding.look[1].node == binding.actors[1])
binding.look[2] = {node = "accessory", expression = "accessory-glance"}
function room_character_binding() return binding end

local nodes = {
    ["room-layered-character"] = actor,
    ["room-window-sash"] = sash,
    ["room-seat:chair"] = chair,
    accessory = accessory
}
local pressed = false
self = {
    find = function(_, id) return assert(nodes[id]) end,
    pressed = function(_, action)
        assert(action == "room-open-window")
        return pressed
    end
}

init()

local function fixed_steps(count)
    for _ = 1, count do
        tick = tick + 1
        update(1 / 60)
    end
end

local function transition(before, gesture, motion, after, count)
    assert(actor.state == "idle" and sash.state == before)
    local first = #events
    local priorChairWrites = chair.writes
    pressed = true
    fixed_steps(1)
    assert(actor.state == gesture and actor.writes == count and sash.state == before)
    fixed_steps(before == "closed" and 13 or 16)
    assert(actor.writes == count and sash.state == before and sash.writes == count - 1)
    assert(#events == first)
    fixed_steps(1)
    assert(sash.state == motion and sash.writes == count)
    if before == "closed" then
        local seatEvent, sashEvent = events[first + 1], events[first + 2]
        assert(#events == first + 2 and seatEvent[1] == tick and sashEvent[1] == tick)
        assert(seatEvent[2] == "chair" and seatEvent[3] == "turning")
        assert(sashEvent[2] == "sash" and sashEvent[3] == "opening")
        assert(chair.writes == priorChairWrites + 1)
    else
        assert(#events == first + 1 and events[first + 1][2] == "sash")
        assert(chair.writes == priorChairWrites)
    end
    update(0.5)
    assert(actor.writes == count and sash.writes == count)

    -- The runtime publishes the terminal states for both animators.
    actor.state = "idle"
    update(0.05)
    update(0.15)
    assert(actor.writes == count and sash.state == motion and sash.writes == count)
    assert(actor.expression == "" and accessory.expression == "previous-expression")
    pressed = false
    sash.state = after
    chair.state = "parked"
    update(0.05)
    assert(actor.expression == binding.look[1].expression and accessory.expression == "accessory-glance")
    assert(actor.expressionWeight == accessory.expressionWeight and actor.expressionWeight > 0)
    update(0.15)
    assert(actor.expressionWeight == 1 and accessory.expressionWeight == 1)
    update(0.6)
    assert(actor.expressionWeight > 0 and actor.expressionWeight < 1)
    update(0.2)
    assert(actor.expression == "" and accessory.expression == "previous-expression")
    assert(actor.expressionWeight == 0.4 and accessory.expressionWeight == 0.4)
    update(0.05)
    assert(actor.expression == "" and accessory.expression == "previous-expression")
end

transition("closed", "reach-window", "opening", "open", 1)
transition("open", "draw-window-shut", "closing", "closed", 2)
transition("closed", "reach-window", "opening", "open", 3)

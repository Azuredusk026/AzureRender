local function animator(state)
    local node = {state = state, writes = 0}
    function node:has(kind) return kind == "azure.animator" end
    function node:get(kind, key)
        assert(self:has(kind))
        if key == "locomotion" then return false end
        assert(key == "state")
        return self.state
    end
    function node:set(kind, key, value)
        assert(self:has(kind) and key == "state")
        self.state, self.writes = value, self.writes + 1
    end
    return node
end

local actor, sash = animator("idle"), animator("closed")
local nodes = {["room-layered-character"] = actor, ["room-window-sash"] = sash}
local pressed = false
self = {
    find = function(_, id) return assert(nodes[id]) end,
    pressed = function(_, action)
        assert(action == "room-open-window")
        return pressed
    end
}

init()

local function transition(before, gesture, motion, after, count)
    assert(actor.state == "idle" and sash.state == before)
    pressed = true
    update(0.1)
    assert(actor.state == gesture and actor.writes == count and sash.state == before)
    update(0.15)
    assert(actor.writes == count and sash.state == before and sash.writes == count - 1)
    update(0.05)
    assert(sash.state == motion and sash.writes == count)
    update(0.5)
    assert(actor.writes == count and sash.writes == count)

    -- The runtime publishes the terminal states for both animators.
    actor.state = "idle"
    update(0.05)
    update(0.15)
    assert(actor.writes == count and sash.state == motion and sash.writes == count)
    pressed = false
    sash.state = after
    update(0.05)
end

transition("closed", "reach-window", "opening", "open", 1)
transition("open", "draw-window-shut", "closing", "closed", 2)
transition("closed", "reach-window", "opening", "open", 3)

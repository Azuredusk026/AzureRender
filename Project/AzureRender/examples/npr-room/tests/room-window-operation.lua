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
local pressed = true
self = {
    find = function(_, id) return assert(nodes[id]) end,
    pressed = function(_, action)
        assert(action == "room-open-window")
        return pressed
    end
}

init()
update(0.1)
assert(actor.state == "reach-window" and actor.writes == 1 and sash.state == "closed")
update(0.15)
assert(actor.writes == 1 and sash.state == "closed" and sash.writes == 0)
update(0.05)
assert(sash.state == "open" and sash.writes == 1)

pressed = false
actor.state = "idle" -- The graph publishes idle at the end of the gesture.
update(0.05)
update(0.15)
pressed = true
update(0.05)
assert(actor.state == "idle" and actor.writes == 1 and sash.state == "open" and sash.writes == 1)

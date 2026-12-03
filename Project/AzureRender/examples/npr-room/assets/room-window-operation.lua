local player

function init()
    player = new_bound_action_player(self, {"room-layered-character"}, "idle", {
        {
            input = "room-open-window",
            state = "reach-window",
            afterSeconds = 0.8,
            blendSeconds = 0.12,
            requires = {node = "room-window-sash", states = {"closed"}},
            events = {{time = 0.3, node = "room-window-sash", state = "open"}}
        }
    })
end

function update(dt)
    player:update(dt)
end

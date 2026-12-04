local selected = {}
local router = new_room_body_gates(function(signal) selected[#selected + 1] = signal end, {
    gate = {
        arrivals = {
            {id = "publish", kind = "state", from = "walk", conditions = {
                {field = "Index", operation = "gt", value = 5},
                {field = "Pause", operation = "false"}
            }}
        },
        departures = {
            {id = "done", signal = "draw", conditions = {{field = "Index", operation = "eq", value = 8}}}
        }
    }
})

assert(not router:advance({Index = 8}))
assert(not router:enter("gate", "state", "sit", {Index = 7, Pause = false}))
assert(not router:enter("gate", "state", "walk", {Index = 5, Pause = false}))
assert(not router:enter("gate", "state", "walk", {Index = 7, Pause = true}))
assert(router:enter("gate", "state", "walk", {Index = 7, Pause = false}) == "publish")
assert(not router:advance({Index = 7}))
assert(#selected == 0)
assert(router:advance({Index = 8}) == "done")
assert(not router:advance({Index = 8}))
assert(#selected == 1 and selected[1] == "draw")

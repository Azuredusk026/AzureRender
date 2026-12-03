function room_character_binding()
    local chair = "room-seat:chair"
    local parked = {{node = chair, states = {"parked"}}}
    return {
        actors = {"room-layered-character"},
        opening = {
            duration = 0.8,
            requires = parked,
            events = {
                {time = 0.23703703, node = chair, state = "turning"},
                {time = 0.24683195, node = "room-window-sash", state = "opening"}
            }
        },
        closing = {
            duration = 0.8,
            requires = parked,
            events = {
                {time = 0.23703703, node = chair, state = "returning"},
                {time = 0.24683195, node = "room-window-sash", state = "closing"}
            }
        },
        look = {
            {
                node = "room-layered-character",
                expression = [=[
                    {"schemaVersion":1,"id":"window-glance","skeletonFingerprint":"expression-v1-fnv64:82939673d845f0bd",
                     "bones":[{"path":"hips/spine/head","rotation":[0,-0.2079117,0,0.9781476]}]}
                ]=]
            }
        }
    }
end

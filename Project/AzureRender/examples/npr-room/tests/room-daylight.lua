local step = 1 / 60
local rotation, sky, saved, stamp, key, writable, writes
local daytime = "20261204120000"
local morning, dusk = {0, 26, 38}, {0, -50, 12}

local sky_node = {}
function sky_node:set(kind, field, value)
    assert(kind == "azure.animator" and field == "state")
    sky = value
end
function sky_node:get(kind, field)
    assert(kind == "azure.animator" and field == "state")
    return sky
end
self = {}
function self:find(node)
    if node == "room-window-dusk" then return sky_node end
    assert(node == "room-daylight-morning" or node == "room-daylight-dusk")
    return {get = function(_, kind, field)
        assert(kind == "azure.transform" and field == "rotation")
        return node == "room-daylight-morning" and morning or dusk
    end}
end
function self:get(kind, field)
    return self:find("room-daylight-morning"):get(kind, field)
end
function self:set(kind, field, value)
    assert(kind == "azure.transform" and field == "rotation")
    rotation = value
end
function self:local_datetime() return stamp end
function self:pressed(action) return key == action end
function self:read_save(slot)
    assert(slot == "room-daylight")
    return saved
end
function self:try_write_save(slot, value)
    assert(slot == "room-daylight")
    if not writable then return false end
    saved = value
    writes = writes + 1
    return true
end

local function launch(profile, time)
    rotation, sky, saved, stamp, key, writable, writes = nil, nil, profile, time, nil, true, 0
    init()
end
local function tap(action)
    key = action
    update(step)
    key = nil
end
local function advance(frames)
    for _ = 1, frames do update(step) end
end
local function expect(phase, expected)
    assert(sky == phase, tostring(sky) .. " expected " .. phase)
    for axis, value in ipairs(expected) do
        assert(math.abs(rotation[axis] - value) < 1e-6)
    end
end

launch(nil, "20261204010000")
expect("morning", morning)
assert(writes == 0 and saved == nil)
tap("room-toggle-daylight")
assert(sky == "dimming" and saved[2] == "manual" and saved[3] == "dusk")
advance(14)
assert(math.abs(rotation[2] - (morning[2] + dusk[2]) * 0.5) < 1e-6)
tap("room-toggle-daylight")
advance(14)
assert(sky == "dimming" and saved[3] == "morning")
sky = "dusk"
expect("dusk", dusk)
advance(30)
assert(sky == "brightening" and rotation[2] == morning[2])

launch({1, "manual", "dusk"}, daytime)
expect("dusk", dusk)
tap("room-auto-daylight")
assert(saved[2] == "automatic" and sky == "brightening")
advance(29)
sky = "morning"
expect("morning", morning)

for _, boundary in ipairs({
    {"20261204055959", "dusk", dusk},
    {"20261204060000", "morning", morning},
    {"20261204175959", "morning", morning},
    {"20261204180000", "dusk", dusk},
    {"20261205000000", "dusk", dusk},
}) do
    launch({1, "automatic"}, boundary[1])
    expect(boundary[2], boundary[3])
    assert(writes == 0)
end

launch({1, "automatic"}, "20261204175959")
stamp = "20261204180000"
advance(89)
assert(sky == "dimming" and math.abs(rotation[2] - dusk[2]) < 1e-6 and writes == 0)

launch(nil, daytime)
writable = false
tap("room-auto-daylight")
tap("room-toggle-daylight")
expect("morning", morning)
assert(writes == 0)
launch({2, "manual", "dusk"}, daytime)
tap("room-toggle-daylight")
expect("morning", morning)
assert(saved[1] == 2 and writes == 0)

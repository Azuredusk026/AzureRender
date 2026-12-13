-- Attach to the node which owns azure.atmosphere.
-- Local solar time: 6 h at the eastern horizon, 12 h on the meridian.
local periodSeconds = 90
local startHour = 5.5
local noonElevation = 63
local eastAzimuth = 20
local phase = (startHour - 6) * math.pi / 12
local tilt = math.rad(noonElevation)
local east = math.rad(eastAzimuth)

local function publish()
    local along = math.cos(phase)
    local across = math.sin(phase) * math.cos(tilt)
    local up = math.sin(phase) * math.sin(tilt)
    local x = along * math.sin(east) - across * math.cos(east)
    local z = -along * math.cos(east) - across * math.sin(east)
    local pitch = math.atan(-up, -z)
    local yaw = math.asin(math.max(-1, math.min(1, -x)))
    self:set("azure.transform", "rotation", {math.deg(pitch), math.deg(yaw), 0})
end

function init()
    assert(periodSeconds > 0 and noonElevation > 0 and noonElevation <= 90)
    publish()
end

function update(dt)
    phase = (phase + dt * 2 * math.pi / periodSeconds) % (2 * math.pi)
    publish()
end

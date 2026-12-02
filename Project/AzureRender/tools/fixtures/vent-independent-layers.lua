local update_actions, init_actions = update, init
local actor, sash, tick
local angle = 0

local function weight(period)
    local phase = tick % period
    return 1 - math.abs(2 * phase / period - 1)
end

local function render_layers()
    local layers = {}
    for _, layer in ipairs(overlay_layers) do
        local radians = math.rad(layer.degrees) / 2
        local vector = {0, 0, 0, math.cos(radians)}
        vector[layer.axis] = math.sin(radians)
        layers[#layers + 1] = string.format(
            '{"id":"%s","weight":%.9f,"bones":[{"path":"%s","rotation":[%.9f,%.9f,%.9f,%.9f]}]}',
            layer.id, weight(layer.period), layer.path, vector[1], vector[2], vector[3], vector[4])
    end
    local expression = string.format(
        '{"schemaVersion":3,"id":"vent-layers","skeletonFingerprint":"%s","boneLayers":[%s]}',
        overlay_fingerprint, table.concat(layers, ","))
    actor:set("azure.animator", "expression", expression)
end

function init()
    init_actions()
    actor, sash = assert(self:find("operator")), assert(self:find("vent"))
    tick = 0
    render_layers()
end

function update(delta)
    update_actions(delta)
    local state = sash:get("azure.animator", "state")
    local target = state == "open" and 64 or 0
    local step = 100 * delta
    angle = angle + math.max(-step, math.min(step, target - angle))
    sash:set("azure.transform", "rotation", {0, 0, angle})
    tick = tick + 1
    render_layers()
end

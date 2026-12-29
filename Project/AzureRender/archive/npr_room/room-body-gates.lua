local comparisons = {
    ["true"] = function(value) return value == true end,
    ["false"] = function(value) return value == false end,
    gt = function(value, limit) return math.type(value) == "integer" and value > limit end,
    lt = function(value, limit) return math.type(value) == "integer" and value < limit end,
    eq = function(value, limit) return math.type(value) == "integer" and value == limit end,
    ne = function(value, limit) return math.type(value) == "integer" and value ~= limit end
}

local function satisfies(conditions, parameters)
    for _, rule in ipairs(conditions) do
        if not comparisons[rule.operation](parameters[rule.field], rule.value) then return false end
    end
    return true
end

function new_room_body_gates(select_motion, catalog)
    local router, waiting = {}, nil

    function router:enter(identity, kind, carrier, parameters)
        local gate = assert(catalog[identity], "Unknown room body gate: " .. tostring(identity))
        for _, arrival in ipairs(gate.arrivals) do
            if arrival.kind == kind and (not arrival.from or arrival.from == carrier)
                and satisfies(arrival.conditions, parameters) then
                waiting = gate
                return arrival.id
            end
        end
        return false
    end

    function router:advance(parameters)
        if not waiting then return false end
        for _, departure in ipairs(waiting.departures) do
            if satisfies(departure.conditions, parameters) then
                waiting = nil
                select_motion(departure.signal)
                return departure.id
            end
        end
        return false
    end

    function router:clear()
        waiting = nil
    end

    return router
end

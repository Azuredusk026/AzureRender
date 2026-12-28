-- Bind validated choices or bounded numbers to a save transaction and optional component properties.
Preferences = {}
local function choice(row, value)
    for i,v in ipairs(row.choices or {}) do if v == value then return i end end
end

local function valid(row, value)
    if row.choices then return choice(row, value) ~= nil end
    return type(value) == "number" and value >= row.lo and value <= row.hi and math.tointeger(value)
end

function Preferences.bind(profile, store, fields, target, changed)
    local current, schema, locked, service = {}, {}, {}, {}
    local function apply(row, v, saved)
        current[row.id] = v
        if row.target and (not row.pending or saved) then
            target:set(row.target, row.field, v)
            if row.pending then target:set(row.target, "pending", true) end
        end
        if row.change then changed(row.change, v, row) end
    end
    for _, row in ipairs(fields) do
        assert(not schema[row.id] and valid(row, row.initial), "Invalid preference " .. row.id)
        schema[row.id] = row
        local value
        if row.slot then
            local raw = store:read_save(row.slot)
            if raw ~= nil then
                if type(raw) == "table" and #raw == 2 and raw[1] == 1 and valid(row, raw[2]) then
                    value = raw[2]
                else
                    locked[row.id] = true
                end
            end
        else
            value = profile.get(row.id)
        end
        if valid(row, value) then apply(row, value, true)
        else apply(row, row.initial, false) end
    end
    function service.get(key) return current[key] end
    function service.index(key) return choice(schema[key], current[key]) end
    function service.set(key, v)
        local row = schema[key]
        if not row or locked[key] or not valid(row, v) then return false end
        if v == current[key] then return true end
        if row.slot then
            local old = store:read_save(row.slot)
            if old ~= nil and (type(old) ~= "table" or #old ~= 2 or old[1] ~= 1 or old[2] ~= current[key]) then
                return false
            end
            if not store:try_write_save(row.slot, {1, v}) then return false end
        elseif not profile.preference(key, v) then return false end
        apply(row, v, true)
        return true
    end
    function service.change(key, step)
        local row = schema[key]
        if not row then return false end
        if row.choices then
            return service.set(key, row.choices[(service.index(key) - 1 + step) % #row.choices + 1])
        end
        return service.set(key, math.min(row.hi, math.max(row.lo, current[key] + row.step * step)))
    end
    return service
end

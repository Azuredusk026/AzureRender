function new_room_first_points(host, availableFrom, amount)
    local slot = "room-first-points"
    local grant = {}

    function grant:credit()
        local record = host:read_save(slot)
        return type(record) == "table" and record[1] == 1 and record[2] == amount and amount or 0
    end

    function grant:ensure()
        if host:read_save(slot) ~= nil or host:local_datetime() < availableFrom then return true end
        return host:try_write_save(slot, {1, amount})
    end

    return grant
end

function new_room_wallet(host, catalog, additionalPoints)
    local wallet, entries, spent, owned = {}, nil, 0, {}
    local slot = "room-purchases"

    local function earnedPoints()
        local value = host:read_save("work-calendar")
        if type(value) ~= "table" or type(value[2]) ~= "table" then return 0 end
        if value[1] == 3 then
            local activity = value[6]
            if #value ~= 6 or type(value[4]) ~= "number" or not (value[4] >= 0 and value[4] < math.huge)
                or type(value[5]) ~= "boolean" or type(activity) ~= "table" or #activity ~= 3
                or activity[1] ~= 1 or type(activity[2]) ~= "boolean" or type(activity[3]) ~= "number"
                or not (activity[3] >= 0 and activity[3] <= 1800) then return 0 end
        elseif value[1] ~= 2 then
            return 0
        end
        local growth = value[3]
        if type(growth) ~= "table" or #growth ~= 3 or type(growth[1]) ~= "number"
            or not math.tointeger(growth[1]) or growth[1] < 1 or type(growth[2]) ~= "number"
            or not (growth[2] >= 0 and growth[2] < math.huge) or type(growth[3]) ~= "number" then return 0 end
        return math.max(0, math.tointeger(growth[3]) or 0)
    end

    function wallet:refresh()
        local document = host:read_save(slot)
        local current, used, seen = {}, 0, {}
        if document ~= nil then
            if type(document) ~= "table" or document[1] ~= 1 or type(document[2]) ~= "table" then
                entries, spent, owned = nil, 0, {}
                return false
            end
            for _, row in ipairs(document[2]) do
                local rule = type(row) == "table" and catalog[row[1]]
                if not rule or row[2] ~= rule[1] or seen[row[1]] then
                    entries, spent, owned = nil, 0, {}
                    return false
                end
                current[#current + 1] = row
                seen[row[1]], used = true, used + rule[1]
            end
        end
        local grants = host:read_save("room-unlocks")
        if type(grants) == "table" and grants[1] == 1 and type(grants[3]) == "table" then
            for _, name in ipairs(grants[3]) do
                if type(name) == "string" then seen[name] = true end
            end
        end
        entries, spent, owned = current, used, seen
        return true
    end

    function wallet:balance(gross)
        return math.max(0, (gross or (earnedPoints() + (additionalPoints and additionalPoints() or 0))) - spent)
    end

    function wallet:owns(name)
        return owned[name] == true
    end

    function wallet:bought(name)
        for _, row in ipairs(entries or {}) do
            if row[1] == name then return true end
        end
        return false
    end

    function wallet:offer(name)
        local rule = catalog[name]
        if not rule or self:owns(name) or (rule[2] ~= "" and host:local_datetime() > rule[2]) then return end
        return rule[1], entries ~= nil and self:balance() >= rule[1]
    end

    function wallet:purchase(name)
        if not self:refresh() then return false, "save-failed" end
        if self:owns(name) then return false, "owned" end
        local price, affordable = self:offer(name)
        if not price then return false, "unavailable" end
        if not affordable then return false, "insufficient" end
        local updated = {table.unpack(entries)}
        updated[#updated + 1] = {name, price}
        if not host:try_write_save(slot, {1, updated}) then return false, "save-failed" end
        entries, spent, owned[name] = updated, spent + price, true
        return true
    end

    wallet:refresh()
    return wallet
end

-- Per-director history. A point contains values after all entry actions.
-- Restoring it never executes a node, a choice or a scene handoff again.
Journal = {}

local function time(value)
    return type(value) == "number" and value >= 0 and value <= 86400
end

local function validScalar(expected, value)
    if type(value) ~= type(expected) then return false end
    if type(value) == "string" then return #value <= 4096 and not value:find("\0", 1, true) end
    return type(value) == "boolean" or
           (type(value) == "number" and value >= -9007199254740991 and value <= 9007199254740991)
end

function Journal.open(story, nodes, names)
    local entries, api = {}, {}
    local limit = story.backlogLimit or 128
    assert(type(limit) == "number" and limit >= 1 and limit <= 512 and math.floor(limit) == limit,
           "Invalid history length")
    local function unpackPoint(point)
        if type(point) ~= "table" or #point ~= 11 or (point[1] ~= 1 and point[1] ~= 2)
           or point[2] ~= story.id or point[3] ~= story.revision or not nodes[point[4]]
           or not time(point[5]) or type(point[6]) ~= "boolean" or type(point[7]) ~= "boolean"
           or type(point[8]) ~= "table" or #point[8] ~= #names
           or (point[9] ~= "" and not nodes[point[9]]) or not time(point[10])
           or type(point[11]) ~= "boolean" then return end
        local patch = {}
        for i, name in ipairs(names) do
            local pair = point[8][i]
            if type(pair) ~= "table" or #pair ~= 2 or pair[1] ~= name
                or not validScalar(story.variables[name], pair[2]) then return end
            patch[name] = pair[2]
        end
        return patch
    end

    function api.point(node,seconds,revealed,auto,values,previous,origin,originRevealed)
        local vars = {}
        for i,name in ipairs(names) do vars[i] = {name,values[name]} end
        return {2, story.id, story.revision, node.id, seconds, revealed, auto, vars,
                previous and previous.id or "", origin or 0, originRevealed or false}
    end

    function api.visit(point, reset)
        if reset then entries = {} end
        if #entries == limit then table.remove(entries,1) end
        entries[#entries+1] = point
    end

    function api.update(point) entries[#entries] = point end
    function api.count() return #entries end
    function api.at(index) return entries[index] end
    function api.values(point) return unpackPoint(point) end
    function api.rewind(index)
        local point = entries[index]
        if not point then return end
        local values = unpackPoint(point)
        if not values then return end
        for i = #entries, index+1, -1 do entries[i] = nil end
        return point, values
    end

    -- The host accepts dense arrays up to 1 MiB. Keep a bounded tail for
    -- reopening a game. The live history remains independent of that budget.
    local function cost(p)
        local bytes = 256 + 6 * (#p[2] + #p[4] + #p[9])
        for _, v in ipairs(p[8]) do
            bytes = bytes + #v[1] + 40 + (type(v[2]) == "string" and 6 * #v[2] or 0)
        end
        return bytes
    end
    function api.save(key, point, preview, text, ticket)
        local node = nodes[point[4]]
        local state = {}
        for i=1,11 do state[i] = point[i] end
        state[12] = self:local_datetime()
        if type(state[12])~="string" or #state[12]~=14 or not state[12]:match("^%d+$") then return false end
        state[13] = node.chapter or ""
        state[14] = text or node.text
        state[15] = preview or ""
        state[16] = {}
        local left = 950000 - cost(point) - 6 * (#state[13] + #state[14]) - #state[15]
        if left < 0 then return false end
        -- Bound work in a single script callback independently of the data size.
        local pairsLeft = 1536
        for i = #entries - 1, math.max(1,#entries - 64), -1 do
            pairsLeft = pairsLeft - #names
            if pairsLeft < 0 then break end
            left = left - cost(entries[i])
            if left < 0 then break end
            table.insert(state[16], 1, entries[i])
        end
        if ticket then
            local result = self:commit_save(key, ticket, state)
            return result == "saved", result
        end
        return self:try_write_save(key, state)
    end

    local function describe(state)
        if type(state) ~= "table" then return end
        local legacy = state[1] == 1 and (#state == 11 or #state == 15)
        if not legacy and (state[1] ~= 2 or #state ~= 16 or type(state[12]) ~= "string"
            or #state[12] ~= 14 or not state[12]:match("^%d+$")
            or type(state[13]) ~= "string" or type(state[14]) ~= "string" or type(state[15]) ~= "string"
            or type(state[16]) ~= "table" or #state[16] > 64) then return end
        local point = {}
        for i=1,11 do point[i] = state[i] end
        local patch = unpackPoint(point)
        if not patch then return end
        local node = nodes[point[4]]
        return {point=point, patch=patch, chapter=node.chapter or "",
                text=legacy and node.text or state[14], stamp=legacy and "" or state[12],
                image=legacy and "" or state[15], history=legacy and {} or state[16]}
    end

    function api.inspect(key) return describe(self:read_save(key)) end

    -- Each manual card borrows one exact snapshot from the shared save host.
    -- Never infer vacancy from a parse error, a version mismatch or a missing ticket.
    function api.card(key)
        local view = self:read_save_guarded(key)
        if view[1] == "empty" then return nil, false, view[2] end
        if view[1] == "ready" then return describe(view[3]), true, view[2] end
        return nil, true, nil
    end

    function api.load(key)
        local candidate = api.inspect(key)
        if not candidate or #candidate.history * #names > 1536 then return end
        local rows = {}
        for i,p in ipairs(candidate.history) do
            if not unpackPoint(p) then return end
            if i > #candidate.history - limit + 1 then rows[#rows+1] = p end
        end
        rows[#rows+1] = candidate.point
        entries = rows
        return candidate.point, candidate.patch
    end
    return api
end

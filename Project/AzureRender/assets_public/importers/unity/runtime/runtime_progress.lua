-- Versioned, single-slot transactions. No scene ids, input bindings or widget state.
Progress = {}
local function integer(v, lo, hi)
    return type(v) == "number" and v >= lo and v <= hi and math.tointeger(v)
end

function Progress.validDay(key)
    if type(key) ~= "string" or not key:match("^%d%d%d%d%d%d%d%d$") then return false end
    local year, month, day = tonumber(key:sub(1,4)), tonumber(key:sub(5,6)), tonumber(key:sub(7,8))
    local leap = year % 4 == 0 and (year % 100 ~= 0 or year % 400 == 0)
    local lengths = {31, leap and 29 or 28,31,30,31,30,31,31,30,31,30,31}
    return year > 0 and day > 0 and day <= (lengths[month] or 0)
end

local function scalar(value)
    return type(value) == "boolean" or (type(value) == "string" and #value <= 4096)
        or (type(value) == "number" and math.abs(value) <= 1e12)
end

local function copy(t)
    local data = {}
    for k,v in pairs(t) do data[k] = v end
    return data
end

local function validBucket(bucket, key, value)
    if type(key) ~= "string" or #key == 0 or #key > 192 then return false end
    if bucket == "days" then return Progress.validDay(key) and type(value) == "number" and value >= 0 and value <= 86400 end
    if bucket == "seen" or bucket == "bought" then return value == true end
    if bucket == "equipped" then return type(value) == "string" and #value <= 128 end
    return scalar(value)
end

local buckets = {"seen","bought","equipped","settings","days","story"}
local function restore(saved, rules)
    if saved == nil then
        return {level=1, xp=0, points=0, seconds=0, pending=0, revision=0,
                seen={}, bought={}, equipped={}, settings={}, days={}, story={}}
    end
    if type(saved) ~= "table" or #saved ~= #buckets + 3 or saved[1] ~= 1 then return end
    local raw = saved[3]
    if type(raw) ~= "table" or #raw ~= 5 then return end
    local state = {revision=integer(saved[2], 1, 2147483647), level=integer(raw[1],1,10000000),
                   xp=raw[2], points=integer(raw[3],0,2147483647), seconds=raw[4], pending=raw[5]}
    if not state.revision or not state.level or not state.points or type(state.xp) ~= "number"
        or state.xp < 0 or state.xp >= (rules.thresholds[state.level] or rules.after)
        or type(state.seconds) ~= "number" or state.seconds < 0 or state.seconds > 1e10
        or type(state.pending) ~= "number" or state.pending < 0 or state.pending > 1e10 then return end
    for i, name in ipairs(buckets) do
        local pairsList = saved[3 + i]
        if type(pairsList) ~= "table" or #pairsList > 1024 then return end
        local entries = {}
        for _, pair in ipairs(pairsList) do
            if type(pair) ~= "table" or #pair ~= 2 or not validBucket(name, pair[1], pair[2])
                or entries[pair[1]] ~= nil then return end
            entries[pair[1]] = pair[2]
        end
        state[name] = entries
    end
    -- Older readers saved an empty cursor as a completion marker. Check all
    -- duplicate keys before normalizing, without writing during a load.
    for key,value in pairs(state.story) do
        if value=="" and key:sub(1,6)=="route/" and state.seen[key:sub(7)] then
            state.story[key]=nil
        end
    end
    return state
end

local function serialize(s)
    local result = {1, s.revision, {s.level,s.xp,s.points,s.seconds,s.pending}}
    for _, name in ipairs(buckets) do
        local entries = {}
        for key,value in pairs(s[name]) do
            if #entries == 1024 then return end
            entries[#entries+1] = {key,value}
        end
        result[#result+1] = entries
    end
    return result
end

function Progress.open(store, slot, rules, catalogAccess)
    local s = restore(store:read_save(slot), rules)
    local api = {blocked=not s, dirty=false, fullAccess=catalogAccess=="all"}
    s = s or restore(nil, rules)
    local function commit(nextState)
        if api.blocked then return false end
        nextState.revision = s.revision + 1
        local previous = store:read_save(slot)
        if (previous == nil and s.revision ~= 0) or (previous ~= nil and
            (type(previous) ~= "table" or previous[1] ~= 1 or previous[2] ~= s.revision)) then
            api.blocked = true
            return false
        end
        local payload = serialize(nextState)
        if not payload or not store:try_write_save(slot, payload) then return false end
        s, api.dirty = nextState, false
        return true
    end
    local function set(name, changes, chapter)
        local candidate = copy(s)
        candidate[name] = copy(s[name])
        for k,v in pairs(changes) do
            if not validBucket(name, k, v) then return false end
            candidate[name][k] = v
        end
        if chapter and api.episodes then api.episodes.checkpoint(candidate.story,chapter) end
        return commit(candidate)
    end

    function api.level() return s.level end
    function api.xp() return s.xp end
    function api.nextLevel() return rules.thresholds[s.level] or rules.after end
    function api.points() return s.points end
    function api.pending() return s.pending end
    function api.total() return s.seconds end
    function api.work(day) return s.days[day] or 0 end
    function api.seen(id) return s.seen[id] == true end
    function api.selected(slotId) return s.equipped[tostring(slotId)] end
    function api.get(key, fallback)
        if s.settings[key] ~= nil then return s.settings[key] end
        return fallback
    end
    function api.preference(key, value)
        if not scalar(value) then return false end
        return set("settings", {[key]=value})
    end
    function api.preferences(values) return set("settings", values) end
    function api.story(key) return s.story[key] end
    function api.saveStory(values,chapter) return set("story", values, chapter) end
    function api.complete(chapter, updates)
        if not validBucket("seen", chapter, true) then return false end
        local candidate = copy(s)
        candidate.seen = copy(s.seen)
        candidate.seen[chapter] = true
        candidate.story = copy(s.story)
        for k, v in pairs(updates or {}) do
            if not validBucket("story", k, v) then return false end
            candidate.story[k] = v
        end
        if api.episodes then api.episodes.checkpoint(candidate.story,chapter,true) end
        local cursor="route/"..chapter
        if candidate.story[cursor]=="" then candidate.story[cursor]=nil end
        return commit(candidate)
    end
    function api.permitted(kind, item)
        local rule = item.access
        if rule.kind == "free" then return true end
        if api.fullAccess and (rule.kind == "story" or rule.kind == "purchase") then return true end
        if rule.kind == "story" then return api.seen(rule.chapter) end
        return rule.kind == "purchase" and s.bought[kind .. "/" .. item.key] == true
    end
    local function purchase(kind, item, preferences)
        local rule = item.access
        if rule.kind ~= "purchase" or not integer(rule.price, 1, s.points) then return false end
        local key = kind .. "/" .. item.key
        if not validBucket("bought", key, true) then return false end
        local candidate = copy(s)
        candidate.bought = copy(s.bought)
        candidate.bought[key], candidate.points = true, s.points - rule.price
        if preferences then
            candidate.settings = copy(s.settings)
            for name,value in pairs(preferences) do
                if not validBucket("settings",name,value) then return false end
                candidate.settings[name]=value
            end
        end
        return candidate
    end
    function api.purchase(kind, item, preferences)
        if api.permitted(kind, item) then return true end
        local candidate=purchase(kind,item,preferences)
        return candidate and commit(candidate)
    end
    function api.equip(skin, buy)
        local key=tostring(skin.slot)
        if not validBucket("equipped",key,skin.key) then return false end
        if api.permitted("skins",skin) then return set("equipped",{[key]=skin.key}) end
        if not buy then return false end
        local candidate=purchase("skins",skin)
        if not candidate then return false end
        candidate.equipped=copy(s.equipped)
        candidate.equipped[key]=skin.key
        return commit(candidate)
    end
    function api.unequip(slot)
        if not integer(slot, 1, 2147483647) then return false end
        return set("equipped", {[tostring(slot)] = ""})
    end
    function api.tick(day, dt)
        if api.blocked or type(dt) ~= "number" or not (dt > 0 and dt <= 86400) then return false end
        if s.days[day] == nil and not Progress.validDay(day) then return false end
        local delta = math.min(dt, 86400 - api.work(day))
        s.days[day] = api.work(day) + delta
        s.seconds, s.pending = s.seconds + delta, s.pending + delta
        api.dirty = true
        return true
    end
    function api.revise(day, seconds, memo)
        if not Progress.validDay(day) or (memo ~= nil and (type(memo) ~= "string" or #memo > 4096)) then return false end
        local candidate = copy(s)
        if seconds ~= nil then
            if not validBucket("days", day, seconds) or s.pending > 0 then return false end
            candidate.seconds = math.max(0, s.seconds + seconds - api.work(day))
            candidate.days = copy(s.days)
            candidate.days[day] = seconds
        end
        if memo ~= nil then
            candidate.settings = copy(s.settings)
            candidate.settings["diary/"..day] = memo ~= "" and memo or nil
        end
        return commit(candidate)
    end
    function api.checkpoint()
        if not api.dirty then return not api.blocked end
        return commit(copy(s))
    end
    function api.settle(result)
        if s.pending == 0 then return api.checkpoint() end
        local function reward(rate)
            return math.min(s.pending, rate.hours * 3600) * rate.award / (rate.minutes * 60)
        end
        local candidate = copy(s)
        if api.episodes then
            candidate.story=copy(s.story)
            api.episodes.settle(candidate.story,result)
        end
        local xp = reward(rules.xp)
        if s.level == 1 then xp = math.max(xp, rules.thresholds[1]) end
        if api.episodes and api.episodes.special then xp=api.episodes.special.award(candidate.story,xp) end
        candidate.xp = s.xp + xp
        while candidate.level <= #rules.thresholds and candidate.xp + 1e-8 >= rules.thresholds[candidate.level] do
            candidate.xp = math.max(0, candidate.xp - rules.thresholds[candidate.level])
            candidate.level = candidate.level + 1
        end
        if candidate.level > #rules.thresholds then
            local levels = math.floor((candidate.xp + 1e-8) / rules.after)
            candidate.level = candidate.level + levels
            candidate.xp = math.max(0, candidate.xp - levels * rules.after)
        end
        candidate.points = math.min(2147483647, s.points + math.floor(reward(rules.points) + 1e-8))
        candidate.pending = 0
        return commit(candidate)
    end
    return api
end

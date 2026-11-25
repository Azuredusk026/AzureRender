-- Play the two room props on the authored heroine action clock.
function new_room_window_props(host, config)
    local sash = assert(host:find(config.sash))
    local chair = assert(host:find(config.chair))
    local current, age, opened, used = nil, 0, false, false
    local last = {}

    local function apply(a, b, fraction)
        local v = {}
        for i=1,5 do v[i] = a[i] + (b[i]-a[i])*fraction end
        if v[1] ~= last[1] then sash:set("azure.transform","translation",{0,0,v[1]}) end
        if v[2] ~= last[2] or v[3] ~= last[3] or v[4] ~= last[4] then
            chair:set("azure.transform","translation",{v[2],v[3],v[4]})
        end
        if v[5] ~= last[5] then chair:set("azure.transform","rotation",{0,v[5],0}) end
        last = v
    end

    local props = {}
    function props:tidy()
        if not current then return end
        local endpoint = opened and config.open.tidy or config.close.tidy
        apply(endpoint,endpoint,0)
        current = nil
    end

    function props:motion(state)
        local open = state == "Wild001_Motion8_OpenWindow"
        local close = state == "Wild001_Motion9_CloseWindow"
        if not open and not close then self:tidy(); return end
        local wanted = open and (used and config.reopen or config.open) or config.close
        if current == wanted or (open == opened and not current) then return end
        if current then self:tidy() end
        if opened == open then return end
        current, age = wanted, 0
        if close then used = true end
        local initial = config.poses[current.samples[1]]
        apply(initial,initial,0)
    end

    function props:update(dt)
        if not current then return end
        age = math.min(age+dt,(#current.samples-1)/config.rate)
        if age >= current.sashEvent then opened = current ~= config.close end
        local key = age*config.rate
        local first = math.min(math.floor(key)+1,#current.samples)
        local second = math.min(first+1,#current.samples)
        apply(config.poses[current.samples[first]],config.poses[current.samples[second]],key-math.floor(key))
    end
    apply(config.idle,config.idle,0)
    return props
end

-- One lighting controller, one independent sky selector, any number of sound stems.
Scenery={}

function Scenery.open(view,data,profile,audio,find,highlight)
    local api={}
    local config,sky,bakes=view.scenery,view.skyViews,view.lighting
    local light,window=assert(find(bakes.selector)),assert(find(sky.selector))
    local selector="azure.lighting-selector"
    local entries,times,score={},{},{}
    local base,overlay,previewBase,previewWindow
    local tracks = config.particleClocks or {}
    local palettes, previousSurface = config.periodSurfaces or {}, nil
    local shown, visualTime
    local function sample(time)
        local track = tracks[shown]
        if not track then return end
        visualTime = time % track.duration
        local node = assert(find(track.node))
        node:set_animation_parameter("Phase","float",visualTime/track.duration)
    end
    for _,row in ipairs(data.environments) do
        entries[row.key]=row
        local period=config.periods[row.key]
        if period then times[period]=row.key end
        if sky.targets[row.key]==sky.initial then base=row.key end
    end
    local function allowed(key)
        return entries[key] and profile.permitted("environments",entries[key])
    end
    local function show(time,key)
        local lightIndex=bakes.targets[config.periods[time]].index
        local index=assert(sky.targets[key or time])
        light:set(selector,"index",lightIndex)
        window:set(selector,"index",index)
        local palette = palettes[key or time]
        local surface = palette and assert(palette[config.periods[time]]).id
        if previousSurface ~= surface then
            if previousSurface then assert(find(previousSurface)):set("azure.renderable","visible",false) end
            if surface then assert(find(surface)):set("azure.renderable","visible",true) end
            previousSurface = surface
        end
        if shown ~= (key or time) then
            shown,visualTime = key or time,0
            local part = score[shown]
            sample(part and part.active and not previewBase and part.elapsed or 0)
        end
        highlight(lightIndex)
    end
    local function reset(key,value)
        local part=score[key]
        part.elapsed,part.index,part.active=0,1,value
        if key == shown and value then sample(0) end
        if not value then audio.markers(nil) end
    end
    for key,sequence in pairs(config.sequences or {}) do
        local level=profile.get("mix/level/"..key,100)
        if type(level)~="number" or level<0 or level>100 then level=100 end
        score[key]={program=sequence,level=level}
        reset(key,allowed(key) and profile.get("mix/on/"..key)==true)
    end
    local savedTime=times[profile.get("presentation/light")]
    local savedWindow=profile.get("presentation/window")
    if allowed(savedTime) then base=savedTime end
    if sky.targets[savedWindow] and not config.periods[savedWindow] and allowed(savedWindow) then
        overlay=savedWindow
    end
    show(base,overlay)

    function api.period(name)
        local key=times[name]
        if not allowed(key) then return false,entries[key] end
        if not profile.preference("presentation/light",name) then return false end
        base=key
        show(base,overlay)
        return true
    end
    function api.current() return overlay end
    function api.time() return base end
    function api.audible(row)
        if row.loop then return audio.active(row.loop) end
        return score[row.key] and score[row.key].active or false
    end
    function api.level(row,value)
        if row.loop then return audio.level(row.loop,value) end
        local part=score[row.key]
        if not part then return false end
        if value==nil then return part.level end
        if type(value)~="number" or not math.tointeger(value) or value<0 or value>100 or not allowed(row.key)
                or not profile.preference("mix/level/"..row.key,value) then return false end
        part.level=value
        if part.active then audio.markers(value/100) end
        return true
    end
    function api.sound(row)
        if row.loop then return audio.toggle(row.loop) end
        if not score[row.key] or not allowed(row.key) then return false end
        local active=not api.audible(row)
        if not profile.preference("mix/on/"..row.key,active) then return false end
        reset(row.key,active)
        return true
    end
    function api.select(row,paired,buy)
        local key=row.key
        if entries[key]~=row or config.periods[key] or not sky.targets[key] then return false end
        if buy then
            if allowed(key) or row.access.kind~="purchase" or profile.points()<row.access.price then return false end
        elseif not allowed(key) then return false end
        local enable=overlay~=key and not (paired and api.audible(row))
        local chosen=overlay
        if enable then chosen=key elseif chosen==key then chosen=nil end
        local changes={["presentation/window"]=chosen or ""}
        if paired and row.loop then
            if not audio.change(row.loop,enable,changes,buy and row or nil) then return false end
        else
            if paired and score[key] then changes["mix/on/"..key]=enable end
            if buy then
                if not profile.purchase("environments",row,changes) then return false end
            elseif not profile.preferences(changes) then return false end
            if paired and score[key] then reset(key,enable) end
        end
        overlay=chosen
        show(base,overlay)
        return true
    end

    -- Temporary story cues are independent of the user's owned view and saved time.
    function api.preview(key,enable)
        if not sky.targets[key] then return false end
        if not previewBase then previewBase=base end
        if config.periods[key] then
            previewBase=enable and key or base
        elseif enable then previewWindow=key
        elseif previewWindow==key then previewWindow=nil end
        show(previewBase,previewWindow)
        return true
    end
    function api.restore()
        previewBase,previewWindow=nil,nil
        show(base,overlay)
    end
    function api.step(dt)
        for _,part in pairs(score) do
            if part.active and not previewBase then
                local duration,marks=part.program.duration,part.program.marks
                part.elapsed=part.elapsed+dt
                -- A marker at the end of the cycle belongs to this cycle.
                local epsilon=1.e-9*math.max(1,duration)
                if math.abs(part.elapsed-duration)<=epsilon then part.elapsed=duration end
                for _=1,#marks+1 do
                    local mark=marks[part.index]
                    if mark and part.elapsed+epsilon>=mark[1] then
                        audio.marker(mark[2],part.level/100)
                        part.index=part.index+1
                    elseif not mark and part.elapsed>=duration then
                        part.elapsed=part.elapsed%duration
                        part.index=1
                    else break end
                end
            end
        end
        if tracks[shown] then
            local part = score[shown]
            if part.active and not previewBase then
                sample(part.elapsed)
            else
                sample(visualTime + dt)
            end
        end
    end
    return api
end

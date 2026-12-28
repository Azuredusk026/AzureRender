-- Per-performance voices are separate from the user's saved ambience and playlist.
Score={}

function Score.open(graph,find,start,assign)
    local plan=graph.score
    local music=graph.channels.direction
    local source="azure.audio-source"
    local pending,scheduled,playing,levels={}, {}, {}, {}
    local api={}
    for i=2,#plan.beds do assign(plan.beds[i],"ambient") end

    local function stop(id)
        if not id then return end
        scheduled[id],playing[id],levels[id]=nil,nil,nil
        local n=find(id)
        n:audio_stop()
        n:set(source,"enabled",false)
    end
    local function setGain(id,milliseconds,value)
        local n=find(id)
        n:set(source,"gainFadeMs",milliseconds)
        n:set(source,"volume",value*(id==music and graph.groups.music or graph.groups.ambient))
    end
    local function ramp(id,to,seconds,after)
        local from=levels[id] or 0
        -- The native gain fader accepts at most 10 seconds. Chain the authored
        -- endpoints on the same playing source without seeking or restarting it.
        local total=math.floor(seconds*1000+.5)
        local clock,queued=0,0
        local function step(dt)
            clock=clock+dt*1000
            levels[id]=clock>=total and to or from+(to-from)*clock/total
            if clock+.00001>=total then
                if queued<total or total==0 then setGain(id,0,to) end
                scheduled[id]=nil
                if after then after() end
            elseif clock+.00001>=queued then
                local now=math.floor(clock)
                queued=math.min(total,now+10000)
                setGain(id,queued-now,from+(to-from)*queued/total)
            end
        end
        scheduled[id]=step
        step(0)
    end
    local function play(id,cue)
        stop(id)
        local node=find(id)
        node:set(source,"gainFadeMs",0)
        node:set(source,"startOffsetSeconds",cue.offset)
        if not start(id,cue.asset,0,cue.loop) then return false end
        playing[id]=cue.asset
        ramp(id,cue.gain,cue.fade)
        return true
    end
    local function apply(cue,playlist)
        if cue.track then
            if playlist then playlist(cue.track) end
        elseif cue.bed then play(cue.bed,cue)
        elseif cue.adjust then
            if playing[music]==cue.asset then ramp(music,cue.gain,cue.fade) end
        elseif playing[music] and find(music):audio_playing() then
            ramp(music,0,plan.fadePrevious,function() play(music,cue) end)
        else play(music,cue) end
    end
    function api.command(row,restore,playlist)
        local cue=plan.cues[tostring(row.line)]
        if not cue then return false end
        if not restore then apply(cue,playlist)
        elseif cue.track then pending.track=cue
        elseif cue.bed then pending[cue.bed]=cue
        elseif cue.adjust then pending.adjust=cue
        else pending.music,pending.adjust=cue,nil end
        return true
    end
    function api.resume(playlist)
        if pending.track then apply(pending.track,playlist) end
        if pending.music then apply(pending.music) end
        if pending.adjust then apply(pending.adjust) end
        for _,id in ipairs(plan.beds) do
            if pending[id] then apply(pending[id]) end
        end
        pending={}
    end
    function api.step(dt)
        local score=scheduled[music]
        if score then score(dt) end
        for _,id in ipairs(plan.beds) do
            local fade=scheduled[id]
            if fade then fade(dt) end
        end
    end
    function api.stop()
        pending={}
        stop(music)
        for _,id in ipairs(plan.beds) do stop(id) end
    end
    return api
end

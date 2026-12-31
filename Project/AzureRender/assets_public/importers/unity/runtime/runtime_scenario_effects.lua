-- One story owns the screen effect stack. All timers advance on its presentation clock.
ScenarioEffects={}

local curves={
    DirectionChromaticAberration="chromatic", DirectionMonochromeNoise="noise",
    DirectionAdjustAllUnstable="unstable", VoiceDefectRatio="voice"
}
local pulses={
    DirectionBlackOut="blackout", DirectionScreenMove="move",
    DirectionGlitch1="glitch", CameraStop_1="frame-hold"
}
local layers={"chromatic","noise","blackout","move","glitch"}
local function checked(value,low,high)
    local n=tonumber(value)
    assert(n and n>=low and n<=high,"Invalid story effect argument")
    return n
end
local function lerp(a,b,t) return a+(b-a)*t end

local function weightAt(keys,time)
    local a=keys[1]
    if time<=a.time then return a.value end
    for i=2,#keys do
        local b=keys[i]
        if time+1.e-8<b.time then
            if a.step or b.holdPrevious then return a.value end
            local span=b.time-a.time
            local t=math.max(0,(time-a.time)/span)
            local w=lerp(a.value,b.value,t*t*(3-2*t))
                +span*t*(1-t)*((1-t)*a.outgoing-t*b.incoming)
            return math.min(1,math.max(0,w))
        end
        a=b
    end
    return a.value
end

function ScenarioEffects.open(owner,config)
    local api={}
    local speech=assert(owner:find(config.voice.node))
    local mix="azure.audio-mix"
    local baseline={}
    for _,name in ipairs({"pitch","highPassHz","lowPassHz"}) do baseline[name]=speech:get(mix,name) end
    local queue,active,values={},{},{}
    local now,delay,serial=0,0,0
    local shared=false
    local clip=config.camera
    local cameraNode=clip and assert(owner:find(clip.node))
    local restoreRotation,started
    local blur,blurStart=clip and clip.blur,nil
    local function sampleBlur(time)
        if not blurStart then return end
        local t=time-blurStart
        local value=0
        if t+1.e-8>=blur.duration then blurStart=nil
        else value=weightAt(blur.keys,t) end
        if values.blur~=value then
            owner:set("azure.screen-blur","weight",value)
            values.blur=value
        end
    end
    local function aim(time)
        sampleBlur(time)
        if not started then return end
        local frames=clip.samples
        local t=math.max(0,time-started)
        if t>=clip.duration then
            cameraNode:set("azure.transform","rotation",restoreRotation)
            started,restoreRotation=nil,nil
            return
        end
        local p=t/clip.duration*(#frames-1)
        local index=math.min(math.floor(p)+1,#frames-1)
        local angles={}
        for i=1,3 do angles[i]=lerp(frames[index][i],frames[index+1][i],p-index+1) end
        cameraNode:set("azure.transform","rotation",angles)
    end
    local function set(key,field,value)
        owner:set("azure.screen-"..key,field,value)
    end
    local function voice(r)
        local profile=config.voice
        local high=lerp(baseline.highPassHz,profile.highPassHz,r)
        local start=baseline.lowPassHz>0 and baseline.lowPassHz or 20000
        local low=r==0 and baseline.lowPassHz or start*(profile.lowPassHz/start)^r
        speech:set(mix,"lowPassHz",math.floor(low+.5))
        speech:set(mix,"highPassHz",math.floor(high+.5))
        speech:set(mix,"pitch",lerp(baseline.pitch,profile.pitch,r))
    end
    local function write(key,v)
        if values[key]==v then return end
        if key=="unstable" then
            for _,name in ipairs(layers) do set(name,"unstable",v) end
        elseif key=="voice" then voice(v)
        elseif key=="frame-hold" then set(key,"active",v>0)
        elseif key=="sharing" then
            shared=v>0
            if config.sharing then owner:ui_visible(config.sharing,shared) end
        else set(key,key=="noise" and "opacity" or "ratio",v) end
        values[key]=v
    end
    local function camera(on)
        if values.camera~=on then set("glitch","cameraActive",on) values.camera=on end
    end
    local function stop(key)
        active[key]=nil
        if key=="glitch" then camera(false) end
        if key=="blackout" then set(key,"blind",false) end
        write(key,0)
    end
    local function sample(time)
        for key,event in pairs(active) do
            local elapsed=time-event.start
            if elapsed+1.e-8>=event.duration then
                if event.curve then write(key,event.goal) active[key]=nil else stop(key) end
            elseif event.curve then
                local f=math.max(0,elapsed/event.duration)
                -- The source Ease enum falls back to linear for unknown labels (including "isSine").
                if event.ease=="0" then f=f*(2-f)
                elseif event.ease=="inoutsine" then f=.5-.5*math.cos(math.pi*f)
                elseif event.ease=="insine" then f=1-math.cos(math.pi*f*.5)
                elseif event.ease=="outsine" then f=math.sin(math.pi*f*.5) end
                write(key,lerp(event.origin,event.goal,f))
            elseif key=="glitch" then
                -- An isolated sequence keeps playback deterministic across frame rates.
                while elapsed>=event.nextToggle do
                    event.seed=event.seed*48271%2147483647
                    event.nextToggle=event.nextToggle+lerp(.3,1,event.seed/2147483647)
                    event.on=not event.on
                end
                camera(event.on)
            end
        end
    end
    local function begin(event)
        local key=event.key
        if key=="sharing" then write(key,event.goal) return end
        active[key]=nil
        if event.curve then
            if event.duration<=0 then write(key,event.goal) return end
            event.origin=values[key] or 0
        else
            if event.duration==0 or event.goal==0 then stop(key) return end
            if key=="blackout" then set(key,"blind",event.blind)
            elseif key=="glitch" then
                camera(true)
                event.on,event.nextToggle=true,lerp(.3,1,event.seed/2147483647)
            end
            write(key,event.goal)
        end
        active[key]=event
    end
    function api.step(dt)
        local ending=now+checked(dt,0,86400)
        while queue[1] and queue[1].start<=ending+1.e-9 do
            local item=table.remove(queue,1)
            sample(item.start)
            begin(item)
        end
        sample(ending)
        aim(ending)
        now=ending
    end
    function api.command(row,restore)
        local op,args=row.op,row.args or {}
        if op=="DirectionGameStartCamera" and cameraNode then
            if not restore then
                restoreRotation=restoreRotation or cameraNode:get("azure.transform","rotation")
                started=now
                blurStart=blur and now
                aim(now)
            else aim(math.huge) end
            return true
        end
        if op=="SetDirectionDelaySeconds" then
            delay=restore and 0 or checked(args[1],0,86400)
            return true
        end
        local curve=curves[op]
        local share=op=="ScreenSharing_1_Play" or op=="ScreenSharing_1_End"
        local key=curve or pulses[op] or share and "sharing"
        if not key then return false end
        local wait=key=="voice" and 0 or delay
        if key~="voice" then delay=0 end
        local target=key=="frame-hold" and 1 or share and (op=="ScreenSharing_1_Play" and 1 or 0)
            or checked(args[1],0,1)
        local duration=share and -1 or checked(args[2] or 0,-1,86400)
        assert(duration>=0 or duration==-1,"Invalid story effect duration")
        if restore then
            if curve then duration=0 elseif duration>=0 then target=0 end
        end
        serial=serial+1
        local event={key=key,goal=target,curve=curve,start=now+wait,
            duration=not curve and duration<0 and math.huge or duration,
            blind=tonumber(args[3])==1,ease=string.lower(tostring(args[3] or "")),
            seed=((row.line or serial)+1)*2654435761%2147483647}
        if wait==0 then begin(event) return true end
        assert(#queue<256,"Too many pending story effects")
        local index=#queue+1
        while index>1 and queue[index-1].start>event.start do index=index-1 end
        table.insert(queue,index,event)
        return true
    end
    function api.stop()
        aim(math.huge)
        queue,active={},{}
        now,delay,serial=0,0,0
        for _,key in ipairs(layers) do stop(key) end
        stop("unstable")
        stop("frame-hold")
        if values.voice then stop("voice") end
        if shared then stop("sharing") end
    end
    return api
end

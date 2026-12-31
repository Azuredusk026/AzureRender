-- Stage cues use the same clock as the command cursor. Only an active cue can
-- uncover the HUD, accept an actor click, or expose a full-screen image.
Direction={}

function Direction.open(player,cfg,actor)
    local plan=cfg.directions
    local prefix=cfg.stage.id.."-"
    local held,hidden,stop,page=false,false,nil,nil
    local active={}
    local api={}
    local function pose(id,class)
        if active[id]==class then return end
        if active[id] then player:ui_class(id,active[id],false) end
        if class then player:ui_class(id,class,true) end
        active[id]=class
    end
    local function alpha(id,value)
        pose(id,"stage-alpha-"..math.floor(math.min(1,math.max(0,value))*plan.opacitySteps+.5))
    end
    local function card(value)
        hidden=not value
        player:ui_visible(prefix.."card",value)
    end
    local function clear()
        if stop then stop() stop=nil end
    end
    local function wait(seconds,update,finish)
        stop=finish
        local state={kind="wait",remaining=seconds}
        state.update=function(dt) update(seconds-state.remaining) end
        state.finish=clear
        update(0)
        return state
    end
    local function focus(spec)
        for _,key in ipairs(cfg.cover) do player:ui_class(key,"modal-covered",false) end
        player:ui_visible(spec.id,true)
        local pointer=spec.id.."-pointer"
        return wait(spec.duration,function(t)
            pose(pointer,"pose-"..math.min(spec.frames-1,math.floor(t/spec.duration*spec.frames)))
        end,function()
            player:ui_visible(spec.id,false)
            pose(pointer,nil)
            for _,key in ipairs(cfg.cover) do player:ui_class(key,"modal-covered",true) end
        end)
    end
    local function cue()
        player:ui_class(cfg.stage.id,"actor-input",true)
        player:ui_visible(actor,true)
        player:ui_visible(plan.prompt,true)
        stop=function()
            player:ui_visible(plan.prompt,false)
            player:ui_visible(actor,false)
            player:ui_class(cfg.stage.id,"actor-input",false)
        end
        return {kind="cue",finish=clear}
    end
    local function dark(on)
        held=on
        player:ui_visible(plan.fade,on)
        if not on then pose(plan.fade,nil) end
    end
    local function project(key)
        if key==page then return end
        if page then player:ui_visible(page,false) pose(page,nil) end
        page=key
        if key then player:ui_visible(page,true) end
    end
    local function credits(spec)
        dark(true)
        alpha(plan.fade,1)
        return wait(spec.pages*spec.period,function(elapsed)
            local which=math.floor(elapsed/spec.period)+1
            local t=elapsed%spec.period
            local tail=t-spec.ramp-spec.hold
            if which>spec.pages or tail>=spec.fade then project(nil) return end
            project(spec.id.."-"..which)
            local gain=1
            if t<spec.ramp then gain=t/spec.ramp
            elseif tail>0 then gain=1-tail/spec.fade end
            alpha(page,gain)
        end,function() project(nil) end)
    end
    function api.command(row)
        local op=row.op
        if op=="DeactivateNormalText" then card(false)
        elseif plan.focus[op] then
            card(false)
            return focus(plan.focus[op])
        elseif op=="ReadNextForScript" and plan.prompt then
            card(false)
            return cue()
        elseif op=="BlackFadeOut" and plan.fade then
            local seconds=tonumber(row.args[1])
            if not seconds or seconds<0 or seconds>600 then return {kind="error",reason="fade"} end
            card(false)
            dark(true)
            if seconds==0 then alpha(plan.fade,1) return end
            return wait(seconds,function(t) alpha(plan.fade,t/seconds) end,function() alpha(plan.fade,1) end)
        elseif op=="StartEndCredits" and plan.credits then
            card(false)
            return credits(plan.credits)
        elseif op=="FinishEndCredits" and plan.fade then dark(false) end
    end
    function api.paint(state)
        local kind=state.kind
        if kind=="line" or kind=="error" then card(true)
        elseif kind=="lead" then card(false)
        elseif kind=="choice" then card(not state.tutorial) end
        player:ui_visible(prefix.."skip",hidden and (kind=="wait" or kind=="lead"))
    end
    function api.stop()
        clear()
        if held then dark(false) end
        player:ui_visible(prefix.."skip",false)
        card(true)
    end
    return api
end

-- The native screen clock emits two visibility edges. The projection owns its
-- animated tail, and cancellation removes it immediately even during that tail.
function Direction.media(player,cfg,account)
    local screen,plan=cfg.screenEffects,cfg.directions.projection
    local audio=account.audio
    local api,owner={},{}
    local camera=assert(player:find(screen.camera.node))
    local previous,remaining,phase,time,style,restoring
    local pending,stopAt,clock=nil,nil,0
    local function sample(value)
        if style==value then return end
        if style then player:ui_class(plan.id,style,false) end
        if value then player:ui_class(plan.id,value,true) end
        style=value
    end
    local function change(name)
        phase,time=name,0
        sample(name and name.."-0" or nil)
        player:ui_visible(plan.id,name~=nil)
    end
    function owner:find(name) return player:find(name) end
    function owner:set(group,key,value)
        player:set(group,key,value)
        if audio.noise and not restoring then audio.noise(group,key,value) end
    end
    function owner:ui_visible(id,on)
        assert(id==plan.id)
        if restoring then change(on and "loop" or nil)
        elseif on then change("enter")
        elseif phase then change("leave") end
    end
    local fx=ScenarioEffects.open(owner,{voice=screen.voice,camera=screen.camera,sharing=plan.id})
    local function resetCamera()
        if previous then camera:set("azure.transform","translation",previous) end
        previous,remaining=nil,nil
    end
    local function sound()
        if pending and clock>=pending.at then
            audio.stage(pending.name,pending.loop)
            stopAt=pending.stop
            pending=nil
        end
        if stopAt and clock>=stopAt then audio.stop("stage") stopAt=nil end
    end
    function api.command(row,restore)
        if row.op=="VoiceDefectRatio" then return true end
        if row.op=="PlaySE" then
            if not restore then
                local a=row.args
                local start=clock+tonumber(a[3])
                local duration=tonumber(a[4])
                pending={name=a[1],loop=tonumber(a[2])==1,at=start,stop=duration>=0 and start+duration}
                sound()
            end
            return true
        end
        if row.op=="DirectionGameStartCamera" and not restore then
            previous=previous or camera:get("azure.transform","translation")
            remaining=screen.camera.duration
            camera:set("azure.transform","translation",plan.opening.position)
            account.actor.pose(plan.opening.body)
            audio.stage(plan.opening.sound,false)
            stopAt=nil
        end
        restoring=restore
        local handled=fx.command(row,restore)
        restoring=false
        return handled
    end
    function api.step(dt)
        clock=clock+dt
        sound()
        if remaining then
            remaining=remaining-dt
            if remaining<=0 then resetCamera() end
        end
        if phase then
            local cue=plan.phases[phase]
            time=time+dt
            if phase=="enter" and time>=cue.duration then
                time,phase=time-cue.duration,"loop"
                cue=plan.phases.loop
            end
            if phase=="leave" and time>=cue.duration then change(nil)
            else
                if phase=="loop" then time=time%cue.duration end
                sample(phase.."-"..math.floor(time/cue.duration*cue.frames))
            end
        end
        fx.step(dt)
    end
    function api.stop()
        fx.stop()
        resetCamera()
        change(nil)
        audio.stop("stage")
        pending,stopAt=nil,nil
    end
    return api
end

-- The room and the reader share the same native passes. Ownership changes at
-- story boundaries. A sustained warning does not drive the one-shot sounds.
function Direction.room(player,plan,account)
    local sequence=account.profile.episodes
    local nextBook,declined
    local warning,signal=false,false
    local api={}
    local function sustain(enabled)
        if warning==enabled then return end
        warning=enabled
        for _,key in ipairs({"noise","glitch","chromatic","blackout","move"}) do
            player:set("azure.screen-"..key,"unstable",enabled and plan.unstable or 0)
        end
        player:set("azure.screen-noise","opacity",enabled and plan.opacity or 0)
    end
    local function disconnectedSignal(enabled)
        if not plan.signal or signal==enabled then return end
        signal=enabled
        player:set("azure.screen-signal","ratio",enabled and plan.signal.start or plan.signal.stop)
    end
    function api.resume()
        local book,i=sequence.next()
        local filtered=warning or nextBook
        nextBook=i==plan.lost and book or nil
        if not nextBook then declined=nil end
        sustain(i==plan.warning)
        disconnectedSignal(nextBook~=nil)
        if warning or nextBook then account.audio.filter(plan.filters)
        elseif filtered then account.audio.filter(nil) end
    end
    function api.disconnected() return nextBook~=nil end
    function api.ready(explicit)
        if nextBook and (explicit or not declined) and sequence.reconnect() then return nextBook end
    end
    function api.pause(book)
        if nextBook and book.id==nextBook.id then declined=true end
        if warning or nextBook then account.audio.filter(nil) end
        sustain(false)
        disconnectedSignal(false)
        nextBook=nil
    end
    return api
end

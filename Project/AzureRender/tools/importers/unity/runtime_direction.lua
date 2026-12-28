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

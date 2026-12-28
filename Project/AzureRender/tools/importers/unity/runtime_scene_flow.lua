-- Scene requests advance only on native resource readiness. Authored animations gate activation.
SceneFlow={}

function SceneFlow.special(config,profile)
    local rule=config.special
    if not rule then return false end
    for i,id in ipairs(rule.ids) do
        if not profile.seen(id) then return i==rule.next end
    end
    return false
end

local function animation(player,config,previous)
    return function(key,seconds)
        local state=config.states[key]
        if key=="loop" then seconds=seconds%state.duration end
        local n=math.min(math.floor(seconds/state.duration*state.frames+0.00001),state.frames)
        local name=key.."-"..n
        if name~=previous then
            player:ui_class("flow-canvas",previous,false)
            player:ui_class("flow-canvas",name,true)
            previous=name
        end
        return seconds>=state.duration
    end
end

function SceneFlow.load(player,config,profile,master)
    local paint=animation(player,config,"loop-0")
    local content=config.stage=="transition"
    local finish=SceneFlow.special(config,profile) and "error" or "finish"
    local elapsed,first,request,problem,closing=0,true,false,false,nil
    local uri=config.target
    if config.stage=="assets" then
        for name,count in pairs(config.counts) do
            assert(#master[name]==count,"Incomplete project data: "..name)
        end
    end
    local function showError()
        problem,elapsed=true,0
        local locale=profile.get(config.language,config.locale)
        local function text(label)
            local words=config.messages[label]
            return words[locale] or words[config.locale]
        end
        player:ui_text("flow-problem",text("problem"))
        player:ui_text("flow-retry",text("accept"))
        player:ui_text("flow-quit",text("exit"))
        player:ui_visible("flow-help",true)
    end
    local api={}
    function api.step(dt)
        elapsed=elapsed+dt
        if problem then
            paint("error",elapsed)
            if player:pressed("ui.click:flow-retry") then
                player:cancel_level_load()
                player:ui_visible("flow-help",false)
                first,problem,request,closing,elapsed=true,false,false,nil,0
            elseif player:pressed("ui.click:flow-quit") or player:pressed("ui.close") then
                player:request_player_exit()
            end
            return
        end
        if first then
            first=false
            player:preload_level(uri)
            paint("loop",elapsed)
            return
        end
        if player:level_load_error()~="" then showError() return end
        if request then return end
        if not player:level_ready(uri) or (content and elapsed<config.minimumSeconds) then
            closing=nil
            paint("loop",elapsed)
            return
        end
        if content then
            closing=closing and closing+dt or 0
            if not paint(finish,closing) or closing<config.finishSeconds then return end
        end
        request=true
        player:load_level(uri)
    end
    return api
end

function SceneFlow.room(player,config,profile)
    local paint=animation(player,config,"reveal-0")
    local state=SceneFlow.special(config,profile) and "errorReveal" or "reveal"
    local elapsed=0
    local api={}
    function api.leave()
        if state=="exit" then return end
        elapsed,state=0,"exit"
        player:ui_visible("flow-canvas",true)
        paint(state,0)
    end
    function api.step(dt)
        if not state then return false end
        elapsed=elapsed+dt
        if not paint(state,elapsed) then return true end
        if state=="exit" then player:request_player_exit() return true end
        player:ui_visible("flow-canvas",false)
        state=nil
        return false
    end
    return api
end

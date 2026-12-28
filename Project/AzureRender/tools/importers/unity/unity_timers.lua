-- A single fixed-step clock drives interval and elapsed-time views.
local data = datasets.canvas.timers
local settings = data.settings
local current, phase, last, cycle, skipped, retryFinish
local seconds, paused = 0, false
local sound = 1
local plan = datasets.master and datasets.master.timerSpeech
local speak, started, ended
local timerClock, worked = 0, 0

function timerPhase()
    return current and not paused and phase ~= "rest" and "work" or "rest"
end

function timerInteraction()
    if not current then return "tap" end
    if phase=="rest" or paused then return "tapBreak" end
    return "tapWork"
end

local function announce(interval,elapsed,midway)
    if not datasets.canvas.novel then return end
    local mode=current==data.interval and "interval" or "elapsed"
    local id
    if plan then
        speak=speak or Conversation.timer(plan,datasets.master.chapters)
        if interval=="begin" then started=timerClock else ended=timerClock end
        id=speak(interval,mode,{cycle=cycle,midway=midway,total=worked,span=timerClock-started,
            gap=ended and timerClock-ended,planned=settings.work.value*settings.loops.value*60})
    end
    Dialogue.signal(mode=="interval" and interval or elapsed,id)
end

local function chime(name)
    if not data.chimes or sound == 0 then return end
    if datasets.canvas.account and not Account.setting("timerEnabled",true) then return end
    local clip = name == "pause" and data.chimes.pause or data.chimes.pairs[sound][name]
    local src = assert(self:find(data.chimes.node))
    src:audio_stop()
    src:set("azure.audio-source", "asset", clip)
    src:try_audio_play()
end

function timerSound(index, preview)
    sound = index
    for _, menu in ipairs(datasets.canvas.menus) do
        for _, item in ipairs(menu.items) do
            if item.op == "chime" then self:ui_class(item.id, "selected", item.value == sound) end
        end
    end
    if preview then chime("start") end
end

local function clockText(value)
    local n = math.max(0, math.floor(value))
    return string.format("%02d:%02d:%02d", n // 3600, (n // 60) % 60, n % 60)
end

local function updateNumber(row, value)
    row.value = math.max(row.min, math.min(row.max, value))
    self:ui_text(row.text, tostring(row.value))
    self:ui_text(row.summary, tostring(row.value))
end

local storage, selectors, mode = data.storage, {}
local pending, submitted

local function checked(key,value)
    if key=="name" then
        -- Input and profile strings are UTF-8. The game sandbox only provides the string library.
        if type(value)~="string" or value:find("%c") then return end
        local _,length=value:gsub("[^\128-\191]","")
        if length<=storage.lengths.name then return value end
    elseif type(value)=="number" and value>=settings[key].min and value<=settings[key].max then
        return math.tointeger(value)
    end
end

local function saved(slot,key,default)
    local value=Account.profile.get(storage.prefix..slot..key)
    return checked(key,value) or default
end

local function save(values)
    local changes={}
    for key,value in pairs(values) do
        local path=storage.prefix..key
        if Account.profile.get(path)~=value then changes[path]=value end
    end
    return not next(changes) or Account.profile.preferences(changes)
end

local function selectMode(value)
    mode=value
    for _,id in ipairs(selectors[mode].hide) do self:ui_visible(id,false) end
    for _,id in ipairs(selectors[mode].show) do self:ui_visible(id,true) end
    for key,selector in pairs(selectors) do self:ui_class(selector.trigger,"timer-selected",key==mode) end
end

function timerSwitch(switch)
    if current or mode==switch.timerMode then return end
    if save({mode=switch.timerMode}) then selectMode(switch.timerMode) end
end

function timerPreset(preset)
    if current then return false end
    local changes={}
    for key,value in pairs(preset) do
        local row=settings[key]
        local v=math.max(row.min,math.min(row.max,value))
        if v~=row.value then changes[key]=v end
    end
    if storage and not save(changes) then
        if pending then self:ui_visible(storage.panel.."-error",true) end
        return false
    end
    for key,value in pairs(changes) do updateNumber(settings[key],value) end
    return true
end

local function refresh()
    local label = data.labels[paused and "paused" or phase][datasets.canvas.locale]
    self:ui_text(current.phase, label)
    self:ui_visible(current.shade, paused)
    self:ui_image(current.pause .. "-graphic", paused and current.playIcon or current.pauseIcon)
    if current.rest then
        self:ui_visible(current.rest, phase == "rest")
        self:ui_text(current.counter, cycle .. "/" .. settings.loops.value)
    end
    last = nil
end

local function reset(finished)
    if not current then return true end
    local result = current == data.elapsed and "elapsed" or (finished and not skipped and "interval" or "skipped")
    if datasets.canvas.account and not Account.commit(true,result) then
        retryFinish=finished==true
        return false
    end
    retryFinish=nil
    if datasets.canvas.novel then Dialogue.offer(false) end
    announce("finish","countFinish",not finished)
    if storage then self:ui_visible(storage.group,true) end
    self:ui_visible(current.run, false)
    if current == data.interval then
        self:ui_visible(current.summary, true)
        self:ui_visible(current.base, true)
        self:ui_visible(current.edit, true)
    else
        self:ui_visible(current.idle, true)
    end
    current, seconds, paused = nil, 0, false
    return true
end

local function start(timer)
    current, cycle, paused, skipped, worked = timer, 1, false, false, 0
    if storage then self:ui_visible(storage.group,false) end
    self:ui_visible(current.idle, false)
    self:ui_visible(current.run, true)
    if timer == data.interval then
        self:ui_visible(current.summary, false)
        self:ui_visible(current.base, false)
        self:ui_visible(current.edit, false)
        phase, seconds = "work", settings.work.value * 60
    else
        phase, seconds = "elapsed", 0
    end
    refresh()
    chime("start")
    announce("begin","countBegin")
end

local function sample()
    for _,entry in ipairs(pending) do entry.text=self:ui_value(entry.id) end
end

local function submit(choice,quiet)
    if not pending then return true end
    submitted=true
    if not quiet then sample() end
    local changes,selected,valid={}, {},true
    for _,entry in ipairs(pending) do
        local key,text=entry.key,entry.text
        local value
        if key=="name" then
            value=checked(key,text)
        elseif #text<=storage.lengths[key] and text:match("^%d+$") then
            value=checked(key,tonumber(text))
        end
        if value==nil then
            valid=false
            if not quiet then self:ui_set_value(entry.id,tostring(entry.value)) end
        else
            if value~=entry.value then changes[entry.path]=value end
            if choice==entry.index and key~="name" then
                selected[key],changes[key]=value,value
            end
        end
    end
    if choice then changes.mode=storage.modes.interval end
    local ok=(valid or quiet) and save(changes)
    if not quiet then self:ui_visible(storage.panel.."-error",not ok) end
    if not ok then return false end
    for _,entry in ipairs(pending) do
        if changes[entry.path]~=nil then entry.value=changes[entry.path] end
        if not quiet and tostring(entry.value)~=entry.text then
            self:ui_set_value(entry.id,tostring(entry.value))
        end
    end
    for key,value in pairs(selected) do updateNumber(settings[key],value) end
    return true
end

function timerClose(quiet)
    if not submit(nil,quiet) then return false end
    pending=nil
    return true
end

function timerEditing(clicked)
    if pending and not submitted then
        if clicked(storage.panel.."-blur") then submit() else sample() end
    end
    submitted=false
end

function timerSetup(switches,close)
    for _,switch in ipairs(switches) do
        if switch.timerMode~=nil then selectors[switch.timerMode]=switch end
    end
    local stored=Account.profile.get(storage.prefix.."mode")
    selectMode(selectors[stored] and stored or storage.mode)
    for key,row in pairs(settings) do updateNumber(row,saved("",key,row.value)) end
    function Account.timerPresets(menu,item)
        if not item then
            pending={}
            self:ui_visible(menu.id.."-error",false)
            for index,slot in ipairs(storage.slots) do
                for key in pairs(storage.lengths) do
                    local value=saved(slot.."/",key,key=="name" and "" or settings[key].preset)
                    local id=menu.id.."-"..slot.."-"..key
                    pending[#pending+1]={id=id,index=index,key=key,path=slot.."/"..key,value=value,text=tostring(value)}
                    self:ui_set_value(id,tostring(value))
                end
            end
        elseif not current then
            local choice=item.op=="start" and item.value or nil
            if not submit(choice) then return end
            pending=nil
            if close(nil)~=false and choice then
                selectMode(storage.modes.interval)
                start(data.interval)
                self:ui_text(current.time,clockText(seconds))
            end
        end
    end
end

local function advance()
    chime("finish")
    if plan and plan.finishOnLastWork and cycle>=settings.loops.value then
        reset(true)
        return
    end
    if phase == "work" then
        phase, seconds = "rest", settings.rest.value * 60
    elseif cycle < settings.loops.value then
        phase, seconds, cycle = "work", settings.work.value * 60, cycle + 1
    else
        reset(true)
        return
    end
    paused = false
    refresh()
    if datasets.canvas.novel then Dialogue.offer(phase=="rest") end
    announce(phase=="rest" and "rest" or "begin","countRest")
end

function timerStep(dt, clicked, closeMenu)
    timerClock=timerClock+dt
    if current then
        if retryFinish~=nil then
            reset(retryFinish)
        elseif clicked(current.reset) then
            reset()
        elseif clicked(current.pause) then
            paused = not paused
            if paused and datasets.canvas.account then Account.commit(false) end
            if current==data.elapsed and datasets.canvas.novel then Dialogue.offer(paused) end
            chime(paused and "pause" or "start")
            if not plan or current==data.elapsed then
                announce((paused or phase=="rest") and "rest" or "begin",paused and "countRest" or "countBegin")
            end
            refresh()
        elseif current.skip and clicked(current.skip) then
            if phase=="work" then skipped=true end
            advance()
        elseif not paused then
            if phase ~= "rest" then
                local delta=current==data.interval and math.min(dt,seconds) or dt
                worked=worked+delta
                if datasets.canvas.account then Account.work(delta) end
            end
            if current == data.interval then
                seconds = seconds - dt
                if seconds <= 0 then advance() end
            else
                seconds = seconds + dt
            end
        end
    else
        for key, entry in pairs(settings) do
            if clicked(entry.up) then timerPreset({[key]=entry.value+1})
            elseif clicked(entry.down) then timerPreset({[key]=entry.value-1}) end
        end
        for _, timer in ipairs({data.interval, data.elapsed}) do
            if clicked(timer.start) then
                if storage and (timer==data.interval)~=(mode==storage.modes.interval) then return end
                if closeMenu(nil)==false then return end
                start(timer)
                break
            end
        end
    end
    if current then
        local value = current == data.interval and math.ceil(seconds) or math.floor(seconds)
        if last ~= value then
            self:ui_text(current.time, clockText(value))
            last = value
        end
    end
end

function timerRefresh()
    if current then refresh() end
end

function timerReset()
    return reset(retryFinish)
end

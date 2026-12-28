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

function timerPreset(preset)
    if current then return end
    for key, value in pairs(preset) do updateNumber(settings[key], value) end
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
        for _, entry in pairs(settings) do
            if clicked(entry.up) then updateNumber(entry, entry.value + 1)
            elseif clicked(entry.down) then updateNumber(entry, entry.value - 1) end
        end
        for _, timer in ipairs({data.interval, data.elapsed}) do
            if clicked(timer.start) then
                closeMenu(nil)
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

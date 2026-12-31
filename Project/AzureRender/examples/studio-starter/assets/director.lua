-- The narrative service owns the graph, including the suspended mini-game.
local last, notice = nil, 0

local function input(dt)
    if not last or (last.finished and self:pressed("again")) then
        return "open", {}
    elseif self:pressed("vn-save") then
        return "save", {slot="manual"}
    elseif self:pressed("vn-load") then
        return "load", {slot="manual"}
    end
    local step = {seconds=dt, next=self:pressed("vn-next"), select=self:pressed("vn-choose")}
    if last.node == "route" and not step.select then
        if self:pressed("coast") then step.choice = "coast"
        elseif self:pressed("ocean") then step.choice = "ocean" end
    end
    return "step", step
end

local function present(page)
    local speaking = page.node == "route" or page.node == "static"
    local phase = page.finished and 0 or page.variables.locked and 2 or speaking and 1 or 0
    self:find("pip"):set_animation_parameter("phase", "int", phase)
    self:find("lamp"):set("azure.renderable", "visible", page.node == "ferry")
    self:find("meteors"):set("azure.renderable", "visible", page.node == "comet")
    if phase ~= 0 then self:find("Voice"):try_audio_play() end
    self:ui_visible("logbook", page.finished)
    if page.finished then
        self:ui_text("ending", page.variables.locked and "航灯已亮，船只平安。" or "信号未接通，船只暂时抛锚。")
    end
    local label = page.waiting and "校准信标" or page.finished and "本班结束" or
        page.variables.locked and "信号锁定" or page.node == "static" and "频率偏离" or
        page.node == "route" and "选择航线" or "接收呼叫"
    self:ui_text("status", label)
    self:ui_text("vn-next", page.variables.power > 0 and "结束值班" or "接听呼叫")
end

function update(dt)
    local command, args = input(dt)
    args.inspect = true
    local page = self:service("narrative", command, args)
    if not last or last.node ~= page.node or last.finished ~= page.finished or command == "load" then
        present(page)
    end
    if command == "save" or command == "load" then
        local moved = last.node ~= page.node or last.time ~= page.time or last.finished ~= page.finished
        local note = command == "save" and "进度已保存" or moved and "进度已恢复" or "值班记录   /   01"
        self:ui_text("slot", note)
        notice = 2
    elseif notice > 0 then
        notice = notice - dt
        if notice <= 0 then self:ui_text("slot", "值班记录   /   01") end
    end
    if editor_watch then
        editor_watch.story = {node=page.node, seconds=page.time, frozen=page.waiting}
        editor_watch.variables = page.variables
    end
    last = page
end

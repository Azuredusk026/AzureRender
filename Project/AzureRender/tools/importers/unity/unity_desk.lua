-- Use the same journal snapshots for checklist editing, note entry and daily details.
Desk = {}
local config = datasets.canvas.journal
local tools, roles = {}, {}
local selected, editing, stamp
local lastWork, lastMemo, pendingWork, pendingMemo
local prefix = config.calendar .. "-"

local function day() return self:local_datetime():sub(1,8) end
local function status(id,key)
    local messages=datasets.canvas.panels.messages
    self:ui_text(id.."-status",Account.text(key and messages[key] or ""))
end
local function listLines(rows)
    return #rows>0 and table.concat(rows,"\n") or "–"
end

local function display(date)
    local first=Account.setting("weekday",0)
    local grid=Journal.calendar(date,0,first)
    stamp=day()
    selected=grid
    self:ui_text(prefix.."month",string.format("%04d / %02d",grid.year,grid.month))
    self:ui_text(prefix.."selected",string.format("%04d / %02d / %s",grid.year,grid.month,date:sub(7,8)))
    for i=0,6 do self:ui_text(prefix.."weekday-"..i,Account.text(config.week[1+(i+first)%7])) end
    for i,key in ipairs(grid.days) do
        local id=prefix.."day-"..i
        self:ui_text(id,key=="" and "" or string.format("%d",tonumber(key:sub(7,8))))
        self:ui_class(id,"blank",key=="")
        self:ui_class(id,"today",key==stamp)
        self:ui_class(id,"selected",key==date)
        self:ui_class(id,"recorded",key~="" and (Account.profile.work(key)>0 or Account.profile.get("diary/"..key)~=nil))
    end
    self:ui_text(prefix.."todo",listLines(tools.tasks.on(date)))
    self:ui_text(prefix.."habits",listLines(tools.habits.on(date)))
    lastWork=Journal.time(Account.profile.work(date))
    lastMemo=Account.profile.get("diary/"..date,"")
    pendingWork,pendingMemo=lastWork,lastMemo
    self:ui_set_value(prefix.."work",lastWork)
    self:ui_set_value(prefix.."diary",lastMemo)
    status(config.calendar,nil)
end

local function sample()
    if editing=="calendar" then
        pendingWork=self:ui_value(prefix.."work")
        pendingMemo=self:ui_value(prefix.."diary")
    elseif editing=="notes" then
        pendingMemo=self:ui_value(config.notes.id.."-input")
    end
end

local function commit(quiet)
    if editing=="notes" then
        local ok=tools.notes.write(pendingMemo,0)
        if not ok and not quiet then status(config.notes.id,"session") end
        return ok
    end
    if editing~="calendar" or (lastWork==pendingWork and lastMemo==pendingMemo) then return true end
    local work
    if lastWork~=pendingWork then
        work=Journal.duration(pendingWork)
        if not work then
            if not quiet then status(config.calendar,"invalid") end
            return false
        end
    end
    if not Account.profile.revise(selected.selected,work,pendingMemo) then
        if not quiet then status(config.calendar,"session") end
        return false
    end
    lastWork,lastMemo=pendingWork,pendingMemo
    return true
end

function Desk.close()
    sample()
    if not commit(false) then return false end
    editing=nil
    return true
end

function Desk.stop()
    -- The window can already be detached. Use only the last sampled input on shutdown.
    return commit(true)
end

function Account.calendar(menu,item)
    if not item then
        editing="calendar"
        display(day())
        return
    end
    if item.op=="revert" then display(selected.selected) return end
    sample()
    if not commit(false) then return end
    if item.op=="save" then
        display(selected.selected)
        status(menu.id,"saved")
    elseif item.op=="month" then
        display(item.value==0 and day() or Journal.calendar(selected.selected,item.value,0).selected)
    elseif item.op=="date" then
        local date=selected.days[item.value]
        if date and date~="" then display(date) end
    end
end

local function rows(id,kind)
    local list=tools[kind]
    stamp=day()
    for i=1,config[kind].limit do
        local key=id.."-row-"..i
        self:ui_visible(key,i<=list.size())
        if i<=list.size() then
            local checked=list.marked(i,stamp)
            self:ui_text(key,(checked and "[x] " or "[ ] ")..list.text(i))
            self:ui_class(key,"selected",checked)
        end
    end
end

function Desk.handles(id) return roles[id]~=nil end

function Desk.panel(menu,item)
    local kind=roles[menu.id]
    local list=tools[kind]
    local field=menu.panel.field
    editing=kind
    status(menu.id,nil)
    if kind=="notes" then
        if item then
            local delta=item.op=="note" and item.value or 0
            if not list.write(self:ui_value(field),delta) then status(menu.id,"session") return end
        end
        pendingMemo=list.note()
        self:ui_set_value(field,pendingMemo)
        self:ui_text(menu.id.."-status",string.format("%d / %d",list.index(),list.size()))
        return
    end
    if item then
        local ok
        if item.op=="append" then
            local text=self:ui_value(field)
            if not text:match("%S") then status(menu.id,"empty") return end
            if list.size()>=config[kind].limit then status(menu.id,"full") return end
            ok=list.append(text)
            if ok then self:ui_set_value(field,"") end
        elseif item.op=="mark" then
            ok=list.toggle(item.value,day())
            if ok and Account.audio and list.marked(item.value,day()) then Account.audio.cue("task") end
        elseif item.op=="clear" then ok=list.clear(day()) end
        status(menu.id,ok and "saved" or "session")
    end
    rows(menu.id,kind)
end

function Desk.step()
    if not editing then return end
    sample()
    if editing=="calendar" then
        local today=day()
        if stamp~=today and lastWork==pendingWork and lastMemo==pendingMemo then
            display(selected.selected==stamp and today or selected.selected)
        elseif pendingWork==lastWork then
            local now=Journal.time(Account.profile.work(selected.selected))
            if now~=lastWork then
                lastWork,pendingWork=now,now
                self:ui_set_value(prefix.."work",now)
            end
        end
    elseif editing=="habits" and stamp~=day() then rows(config.habits.id,"habits") end
end

function Desk.start()
    for _, kind in ipairs({"notes","tasks","habits"}) do
        local spec=config[kind]
        roles[spec.id]=kind
        tools[kind]=Journal.open(self,spec.slot,kind,spec.limit)
    end
end

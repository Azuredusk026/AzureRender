-- Generic Canvas adapter for the project journal and typed presentation preferences.
local view, data = datasets.canvas, datasets.master
local config, form = view.account, view.preferences
local selectedPage, dirtySeconds = nil, 0
local byRole, byName = {}, {}
Account = {}

function Account.text(key)
    if not key then return "" end
    local row = type(key) == "table" and key or data.text[key]
    if not row then return key end
    local caption = row[view.locale]
    if not caption or caption == "" then caption = row.en or row["zh-Hans"] or "" end
    return (caption:gsub("\\n","\n"))
end

function Account.setting(role, default)
    local field = byRole[role]
    if field and Account.form then return Account.form.get(field.id) end
    return default
end

function Account.set(role, value)
    local field = byRole[role]
    return field and Account.form and Account.form.set(field.id, value)
end

function Account.refresh()
    local p = Account.profile
    local series=p.episodes and p.episodes.special
    local group=series and series.active()
    self:ui_text(config.level,string.format("%d",group and series.progress(group) or p.level()))
end

function Account.commit(finish,result)
    local p = Account.profile
    local ok
    local series=p.episodes and p.episodes.special
    local group=series and series.active()
    local before=group and series.progress(group) or p.level()
    if finish then ok = p.settle(result) else ok = p.checkpoint() end
    local after=group and series.progress(group) or p.level()
    if ok and Account.audio and after > before then Account.audio.cue("level") end
    if ok then dirtySeconds = 0 end
    if finish then Account.refresh() end
    return ok
end

function Account.work(dt)
    if Account.profile.tick(self:local_datetime():sub(1,8),dt) then
        dirtySeconds = dirtySeconds + dt
        if dirtySeconds >= 15 then
            if not Account.commit(false) then dirtySeconds = 0 end
        end
    end
end

function Account.start(language, resetClock)
    Account.profile = Progress.open(self,config.slot,data.economy,config.catalogAccess)
    if view.novel and data.episodes then
        Account.profile.episodes=Episodes.open(data,Account.profile,function()return self:local_datetime() end)
    end
    if Account.profile.pending() > 0 then Account.commit(true) end
    Account.refresh()
    if not form then return end
    for _, field in ipairs(form.fields) do
        byRole[field.role], byName[field.id] = field, field
    end
    local function changed(name,v,field)
        if name == "locale" then language(v)
        elseif name == "clock" then resetClock()
        elseif name == "chime" and view.timers then timerSound(v,false)
        elseif name == "volume" and Account.mix then Account.mix(field.bus,v) end
    end
    Account.form = Preferences.bind(Account.profile,self,form.fields,self,changed)
    resetClock()
end

local function value(field)
    local v = Account.form.get(field.id)
    if field.labels then return Account.text(field.labels[Account.form.index(field.id)]) end
    if type(v) == "number" then return string.format("%d",v) .. (field.suffix or "") end
    return tostring(v)
end

local function show(menu, page)
    selectedPage = page or selectedPage or form.pages[1]
    local prefix = menu.id .. "-"
    for _, id in ipairs(form.pages) do
        self:ui_visible(prefix .. id,selectedPage == id)
        self:ui_class(prefix .. "tab-" .. id, "selected", selectedPage == id)
    end
    for _, row in ipairs(form.fields) do
        if row.page == selectedPage then self:ui_text(prefix .. row.id .. "-value",value(row)) end
    end
    self:ui_text(prefix .. "hint", "")
end

function Account.preferences(menu, item)
    if not item or item.op == "tab" then show(menu,item and item.value) return end
    if item.op ~= "adjust" then return end
    local field = byName[item.value[1]]
    if not field or field.page ~= selectedPage then return end
    local ok = Account.form.change(field.id,item.value[2])
    show(menu)
    local hints = form.hints or {}
    local hint = hints[field.role]
    if not ok then hint = hints.failure end
    self:ui_text(menu.id .. "-hint",Account.text(hint))
end

-- The confirmation freezes the validated pair, so editing a hidden input or
-- reopening the form can never submit a different date.
function Account.birthday(menu,item)
    local calendar=Account.profile.episodes.calendar
    local k=menu.id.."-"
    local function caption(name)return Account.text(menu.messages[name]) end
    local format=caption("question")
    local firstDay=format:find("{1}",1,true)<format:find("{0}",1,true)
    local error=""
    if not item then
        menu.pending=nil
        self:ui_set_value(k.."first","")
        self:ui_set_value(k.."second","")
    elseif not calendar.birthday() then
        if item.op=="edit" then
            menu.pending=nil
        elseif item.op=="review" and not menu.pending then
            local function number(field)
                local raw=self:ui_value(k..field) or ""
                if raw:match("^%d%d?$") then return tonumber(raw) end
            end
            local month,day=number("first"),number("second")
            if firstDay then month,day=day,month end
            if month and day and calendar.valid(month,day) then
                menu.pending={month,day}
            else error=caption("error") end
        elseif item.op=="save" and menu.pending then
            if calendar.register(menu.pending[1],menu.pending[2]) then menu.pending=nil
            else error=caption("error") end
        end
    end
    local saved=calendar.birthday()
    local edit=not saved and not menu.pending
    self:ui_visible(k.."fields",edit)
    self:ui_visible(k.."review",edit)
    self:ui_visible(k.."save",menu.pending~=nil)
    self:ui_visible(k.."edit",menu.pending~=nil)
    self:ui_visible(k.."warning",not saved)
    local names={caption("month"),caption("day")}
    if firstDay then names[1],names[2]=names[2],names[1] end
    self:ui_text(k.."label1",names[1])
    self:ui_text(k.."label2",names[2])
    local body=caption("body")
    if saved then
        local month,day=saved:sub(1,2),saved:sub(3,4)
        if firstDay then month,day=day,month end
        body=names[1].."  "..month.."      "..names[2].."  "..day
    elseif menu.pending then
        body=format:gsub("{0}",tostring(menu.pending[1])):gsub("{1}",tostring(menu.pending[2]))
    end
    if error~="" then body=error.."\n"..body end
    self:ui_text(k.."body",body)
end

function Account.stop()
    if Account.profile then Account.profile.settle() end
end

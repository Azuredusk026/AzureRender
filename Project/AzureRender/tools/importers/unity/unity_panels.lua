-- Optional local desk panels. Input text is always sent back through the text API.
local tools = datasets.canvas.panels
local hidden = false

local function status(menu, name)
    local translations = tools.messages[name]
    self:ui_text(menu.id .. "-status", translations and translations[datasets.canvas.locale] or "")
end

local function month(menu, offset)
    local now = self:local_datetime()
    local year, index, day = tonumber(now:sub(1, 4)), tonumber(now:sub(5, 6)), tonumber(now:sub(7, 8))
    local panel = menu.panel
    panel.stamp, panel.offset = now:sub(1, 8), offset
    local stamp = year * 12 + index - 1 + offset
    local y, m = stamp // 12, stamp % 12 + 1
    local leap = y % 4 == 0 and (y % 100 ~= 0 or y % 400 == 0)
    local lengths = {31, leap and 29 or 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
    local previous = y - 1
    local weekday = previous * 365 + previous // 4 - previous // 100 + previous // 400 + 1
    for i = 1, m - 1 do weekday = weekday + lengths[i] end
    self:ui_text(menu.id .. "-month", string.format("%04d / %02d", y, m))
    for i = 1, 42 do
        local n = i - weekday % 7
        local id = menu.id .. "-day-" .. i
        self:ui_text(id, n >= 1 and n <= lengths[m] and tostring(n) or "")
        self:ui_class(id, "today", offset == 0 and n == day)
    end
end

local function redraw(menu)
    local panel = menu.panel
    local stamp = self:local_datetime():sub(1, 8)
    panel.stamp = stamp
    for i = 1, panel.limit do
        local entry = panel.rows[i]
        local id = menu.id .. "-row-" .. i
        self:ui_visible(id, entry ~= nil)
        if entry then
            local marked = entry.mark == (panel.daily and stamp or "yes")
            self:ui_text(id, (marked and "[x] " or "[ ] ") .. entry.text)
            self:ui_class(id, "selected", marked)
        end
    end
end

function panelOpen(menu)
    local panel = menu.panel
    if panel.kind == "month" then month(menu, 0) return end
    status(menu, nil)
    if not panel.loaded then
        local payload = self:read_save(panel.slot)
        local saved = type(payload) == "table" and payload[1] == 1 and payload[2] or nil
        if panel.kind == "memo" then
            if type(saved) == "string" then self:ui_set_value(panel.field, saved) end
        else
            panel.rows = {}
            for _, row in ipairs(type(saved) == "table" and saved or {}) do
                if #panel.rows == panel.limit then break end
                if type(row) == "table" and type(row[1]) == "string" and type(row[2]) == "string" then
                    panel.rows[#panel.rows + 1] = {text = row[1], mark = row[2]}
                end
            end
        end
        panel.loaded = true
    end
    if panel.kind == "list" then redraw(menu) end
end

function panelItem(menu, item)
    local panel = menu.panel
    if item.op == "month" then
        month(menu, item.value == 0 and 0 or panel.offset + item.value)
        return
    end
    -- The host accepts dense arrays. Keep named fields local to the panel.
    local value
    if panel.kind == "memo" then
        value = self:ui_value(panel.field)
    else
        local stamp = panel.daily and self:local_datetime():sub(1, 8) or "yes"
        if item.op == "append" then
            local text = self:ui_value(panel.field):match("^%s*(.-)%s*$")
            if text == "" then status(menu, "empty") return end
            if #panel.rows >= panel.limit then status(menu, "full") return end
            panel.rows[#panel.rows + 1] = {text = text, mark = ""}
            self:ui_set_value(panel.field, "")
        elseif item.op == "mark" then
            local row = panel.rows[item.value]
            if not row then return end
            row.mark = row.mark == stamp and "" or stamp
        elseif item.op == "clear" then
            for i = #panel.rows, 1, -1 do
                if panel.rows[i].mark == stamp then table.remove(panel.rows, i) end
            end
        end
        value = {}
        for i, row in ipairs(panel.rows) do value[i] = {row.text, row.mark} end
        redraw(menu)
    end
    status(menu, self:try_write_save(panel.slot, {1, value}) and "saved" or "session")
end

function panelStep(clicked, close, menu)
    local panel = menu and menu.panel
    if panel and (panel.daily or panel.kind == "month") then
        if panel.stamp ~= self:local_datetime():sub(1, 8) then
            if panel.daily then redraw(menu) else month(menu, panel.offset) end
        end
    end
    if clicked(tools.hide) or (hidden and self:pressed("ui.close")) then
        close(nil)
        hidden = not hidden
        for _, id in ipairs(tools.groups) do self:ui_class(id, "hud-concealed", hidden) end
        self:ui_class(tools.hide, "restore", hidden)
    end
end

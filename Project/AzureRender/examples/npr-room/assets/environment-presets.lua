-- The active mix and the five snapshots have separate save slots.
local function newEnvironmentPresets(host, count, catalog, access, sounds, rows, names, locale, apply, refresh)
    local target, armed = nil, false
    local function word(en, hans, hant)
        if locale() == 3 then return hans end
        if locale() == 4 then return hant or hans end
        return en
    end
    local function slotName(index) return "environment-preset-" .. index end
    local function label(index) return "ambient-preset-" .. index end
    local phases = {Day = true, Sunset = true, Night = true, Cloudy = true}
    local function currentSky()
        local saved = host:read_save("room-sky")
        if saved == nil then return "Cloudy" end
        if type(saved) == "table" and saved[1] == 1 and phases[saved[2]] then return saved[2] end
    end
    local function valid(snapshot)
        if type(snapshot) ~= "table" or snapshot[1] ~= 1 or type(snapshot[2]) ~= "string"
            or type(snapshot[3]) ~= "table" or not phases[snapshot[4]] then return false end
        local seen = {}
        for _, row in ipairs(snapshot[3]) do
            if type(row) ~= "table" or not names[row[1]] or seen[row[1]]
                or type(row[2]) ~= "number" or row[2] % 1 ~= 0 or row[2] < 0 or row[2] > 100
                or type(row[3]) ~= "boolean" then return false end
            seen[row[1]] = true
        end
        return true
    end
    local function paint()
        for i = 1, count do
            host:ui_class(label(i), "filled", valid(host:read_save(slotName(i))))
            host:ui_class(label(i), "selected", target == i)
        end
        host:ui_class("ambient-store", "selected", armed)
        host:ui_text("ambient-store", armed and word("Cancel", "取消") or word("Save", "保存", "儲存"))
        host:ui_text("ambient-presets-title", word("Presets", "环境预设", "環境預設"))
    end
    local function status(message) host:ui_text("ambient-status", message) end
    local function store(i)
        local previous = host:read_save(slotName(i))
        if previous ~= nil and not valid(previous) then return false end
        local mix = {}
        for index, sound in ipairs(sounds) do
            local row = rows[index]
            if row.volume > 0 then mix[#mix + 1] = {sound[1], row.volume, row.muted} end
        end
        local sky = currentSky()
        return sky and host:try_write_save(slotName(i), {1, catalog:active(), mix, sky})
    end
    local function load(snapshot)
        access:refresh()
        local mix = {}
        for _, row in ipairs(snapshot[3]) do
            if access:state(row[1]) ~= "open" and not row[3] then return false end
            mix[names[row[1]]] = row
        end
        local previous = catalog:active()
        local sky = currentSky()
        if not sky then return false end
        if not catalog:select(snapshot[2]) then return false end
        if sky ~= snapshot[4] and not host:try_write_save("room-sky", {1, snapshot[4]}) then
            catalog:select(previous)
            return false
        end
        if not host:try_write_save("ambient", {1, snapshot[3]}) then
            if sky ~= snapshot[4] then host:try_write_save("room-sky", {1, sky}) end
            catalog:select(previous)
            return false
        end
        for index, row in ipairs(rows) do
            local item = mix[index]
            row.volume, row.muted = item and item[2] or 0, not item or item[3] or item[2] == 0
            apply(index)
        end
        refresh()
        return true
    end
    return function(reset, changed)
        if reset then
            target, armed = nil, false
            paint()
            return
        end
        if changed then
            target, armed = nil, false
            paint()
        end
        if host:pressed("ambient-store") then
            armed = not armed
            status(armed and word("Choose a slot to save", "选择要写入的编号", "選擇要寫入的編號") or "")
            paint()
        end
        for i = 1, count do
            if host:pressed(label(i)) then
                local snapshot = host:read_save(slotName(i))
                if armed then
                    armed = false
                    if store(i) then
                        target = i
                        status(word("Saved", "已保存", "已儲存"))
                    else status(word("Save failed", "保存失败", "儲存失敗")) end
                elseif not valid(snapshot) then
                    status(word("Empty slot", "空白预设", "空白預設"))
                elseif load(snapshot) then
                    target = i
                    status(word("Applied", "已应用", "已套用"))
                else status(word("Preset unavailable", "预设不可用", "預設不可用")) end
                paint()
            end
        end
    end
end

function new_room_timer_presets(host, localize, apply)
    local slot, count = "pomodoro-presets", 5
    local defaults, limits = {25, 5, 2}, {999, 999, 99}
    local saved, open, visible = host:read_save(slot), false, nil
    local rows = {}
    local writable = type(saved) ~= "table" or type(saved[1]) ~= "number" or saved[1] <= 1
    local labels = {
        title = {"プリセット","Presets","预设","預設","Predefinições","프리셋","Наборы"},
        save = {"保存","Save","保存","儲存","Guardar","저장","Сохранить"},
        run = {"開始","Start","开始","開始","Iniciar","시작","Старт"},
        close = {"閉じる","Close","关闭","關閉","Fechar","닫기","Закрыть"},
    }

    local function values(row)
        if type(row) ~= "table" or #row ~= 3 then row = defaults end
        local copy = {}
        for index, limit in ipairs(limits) do
            local value = row[index]
            copy[index] = type(value) == "number" and value % 1 == 0 and value >= 1 and value <= limit
                and value or defaults[index]
        end
        return copy
    end

    for index = 1, count do
        rows[index] = values(type(saved) == "table" and saved[1] == 1 and type(saved[2]) == "table" and saved[2][index])
    end

    local function draw()
        host:ui_text("timer-presets-toggle", localize(labels.title))
        host:ui_text("timer-presets-close", localize(labels.close))
        for index, row in ipairs(rows) do
            host:ui_text("timer-preset-label-" .. index, string.format("%d · %dm / %dm × %d", index, row[1], row[2], row[3]))
            host:ui_text("timer-preset-save-" .. index, localize(labels.save))
            host:ui_text("timer-preset-run-" .. index, localize(labels.run))
        end
    end

    local function setOpen(value)
        open = value
        host:ui_visible("timer-presets-panel", value)
        if value then draw() end
    end

    local function save(index, current)
        if not writable then return end
        local refresh = {}
        for slotIndex, row in ipairs(rows) do
            refresh[slotIndex] = slotIndex == index and values(current) or values(row)
        end
        if host:try_write_save(slot, {1, refresh}) then
            rows = refresh
            draw()
        end
    end

    draw()
    return function(available, current, languageChanged)
        if available ~= visible then
            visible = available
            host:ui_visible("timer-presets-toggle", available)
            if not available and open then setOpen(false) end
        end
        if languageChanged then draw() end
        if not available then return false end
        if host:pressed("timer-presets-toggle") then
            setOpen(not open)
            host:ui_focus(open and "timer-preset-run-1" or "timer-presets-toggle")
        end
        if not open then return false end
        if host:pressed("timer-presets-close") then
            setOpen(false)
            host:ui_focus("timer-presets-toggle")
            return false
        end
        for index, row in ipairs(rows) do
            if host:pressed("timer-preset-save-" .. index) then save(index, current); return false end
            if host:pressed("timer-preset-run-" .. index) and apply(values(row)) then
                setOpen(false)
                host:ui_focus("timer-toggle-button")
                return true
            end
        end
        return false
    end
end

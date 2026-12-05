function new_room_workstation(host, translate)
    local view = {}
    local shown, previous
    local labels = {
        ["room-dial-work-label"] = {"作業", "Focus", "创作", "專注", "Foco", "작업", "Работа"},
        ["room-dial-break-label"] = {"休憩", "Rest", "休息", "休息", "Pausa", "휴식", "Отдых"},
        ["room-dial-rounds-label"] = {"ループ", "Rounds", "循环", "循環", "Voltas", "반복", "Циклы"},
        ["room-habit-shortcut-label"] = {"習慣", "Habits", "习惯", "習慣", "Hábitos", "습관", "Привычки"},
    }

    function view:localize()
        for id, label in pairs(labels) do host:ui_text(id, translate(label)) end
    end

    function view:timer(editable, values)
        if shown ~= editable then
            shown = editable
            host:ui_visible("room-dial-adjustments", editable)
        end
        if editable and previous ~= values then
            previous = values
            host:ui_text("room-dial-work-value", string.format("%d", values[1]))
            host:ui_text("room-dial-break-value", string.format("%d", values[2]))
            host:ui_text("room-dial-rounds-value", string.format("%d", values[3]))
        end
    end

    return view
end

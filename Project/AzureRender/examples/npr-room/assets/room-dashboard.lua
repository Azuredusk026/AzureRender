function new_room_dashboard(host, translate)
    local dashboard = {}
    local second = .5
    local lastMinute, lastLevel, lastSegments
    local timerActive
    local labels = {
        ["room-level-label"] = {"レベル", "Level", "等级", "等級", "Nível", "레벨", "Уровень"},
        ["music-toggle"] = {"音楽", "Music", "音乐", "音樂", "Música", "음악", "Музыка"},
        ["ambient-toggle"] = {"環境音", "Ambience", "环境音", "環境音", "Ambiente", "환경음", "Окружение"},
        ["room-voice-talk"] = {"話す", "Talk", "交谈", "交談", "Conversar", "대화", "Поговорить"},
        ["music-list"] = {"曲一覧", "Tracks", "曲库", "曲庫", "Faixas", "곡 목록", "Треки"},
        ["music-page-prev"] = {"前へ", "Previous page", "上一页", "上一頁", "Anterior", "이전", "Назад"},
        ["music-page-next"] = {"次へ", "Next page", "下一页", "下一頁", "Próxima", "다음", "Далее"},
    }

    function dashboard:localize()
        for id, label in pairs(labels) do host:ui_text(id, translate(label)) end
    end

    function dashboard:update(dt, progress, fraction, active)
        second = second + dt
        if second >= .5 then
            second = 0
            local stamp = host:local_datetime()
            local minute = stamp:sub(1, 12)
            if minute ~= lastMinute then
                host:ui_text("room-clock-day", stamp:sub(1, 4) .. "." .. stamp:sub(5, 6) .. "." .. stamp:sub(7, 8))
                host:ui_text("room-clock-hour", stamp:sub(9, 10) .. ":" .. stamp:sub(11, 12))
                lastMinute = minute
            end
        end
        if timerActive ~= active then
            timerActive = active
            host:ui_class("room-timer-dial", "active", active)
        end
        local level = progress and progress[1] or false
        if level ~= lastLevel then
            host:ui_visible("room-level-ring", level ~= false)
            if level then host:ui_text("room-level-number", string.format("%d", level)) end
            lastLevel = level
        end
        local segments = math.floor(16 * (fraction or 0) + 1e-7)
        if level and segments ~= lastSegments then
            for index = 1, 16 do host:ui_class("room-level-step-" .. index, "earned", index <= segments) end
            lastSegments = segments
        end
    end

    return dashboard
end

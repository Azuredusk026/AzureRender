function new_room_birthday(host, words, translate)
    local slot = "profile-birthday"
    local monthDays = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
    local mode, month, day, acknowledged, failed = "closed", nil, nil, false, false
    local dayFirst, readyToReview
    local profile = {}

    local function valid(monthValue, dayValue)
        return type(monthValue) == "number" and math.tointeger(monthValue) and monthDays[monthValue]
            and type(dayValue) == "number" and math.tointeger(dayValue) and dayValue >= 1 and dayValue <= monthDays[monthValue]
    end

    local function stored()
        local value = host:read_save(slot)
        if value == nil then return "entry" end
        if type(value) == "table" and #value == 3 and value[1] == 1 then
            if valid(value[2], value[3]) then return "saved", math.tointeger(value[2]), math.tointeger(value[3]) end
            if value[2] == 0 and value[3] == 0 then return "entry" end
        end
        return "protected"
    end

    local function text(id, value) host:ui_text("birthday-" .. id, value) end
    local function show(id, visible) host:ui_visible("birthday-" .. id, visible) end
    local function button(id) return host:pressed("birthday-" .. id) end
    local function word(id) return translate(words[id]) end

    local function formatted()
        return (word("confirm"):gsub("{0}", tostring(month)):gsub("{1}", tostring(day)))
    end

    local function fields()
        local first, second = host:ui_value("birthday-first"), host:ui_value("birthday-second")
        if dayFirst then return second, first end
        return first, second
    end

    local function fill(m, d)
        host:ui_set_value("birthday-first", tostring(dayFirst and d or m))
        host:ui_set_value("birthday-second", tostring(dayFirst and m or d))
    end

    local function number(input, maximum)
        if input == "" then return nil end
        local digits = input:match("^%s*([+-]?%d+)%s*$")
        local value = tonumber(digits) or 1
        if value < -2147483648 or value > 2147483647 then value = 1 end
        return math.max(1, math.min(maximum, value))
    end

    local function normalize()
        local m, d = fields()
        month = number(m, 12)
        day = month and number(d, monthDays[month])
        if month then fill(month, day or "") end
        return month and day
    end

    local function display()
        local state, m, d = stored()
        show("open", state ~= "saved")
        show("date", state == "saved")
        if state == "saved" then text("date", dayFirst and (d .. "/" .. m) or (m .. "/" .. d)) end
        text("open", word("title"))
        show("panel", mode ~= "closed")
        show("entry", mode == "entry")
        local first, second = fields()
        readyToReview = mode == "entry" and first ~= "" and second ~= ""
        show("review", readyToReview)
        show("warning", mode == "confirm")
        show("submit", mode == "confirm" and acknowledged)
        if mode == "closed" then return end
        text("first-label", word(dayFirst and "day" or "month"))
        text("second-label", word(dayFirst and "month" or "day"))
        text("review", word("ok"))
        text("submit", word("ok"))
        text("cancel", word("cancel"))
        text("notice", word("warning"))
        text("ack", (acknowledged and "[x] " or "[ ] ") .. word("confirmed"))
        if failed or mode == "protected" then text("message", word("error"))
        elseif month and day then text("message", formatted())
        else text("message", word("body")) end
    end

    function profile:update(languageChanged)
        if languageChanged or dayFirst == nil then
            local m, d
            if mode == "entry" then m, d = fields() end
            dayFirst = translate({0, 0, 0, 0, 1, 0, 1}) == 1
            if m then fill(m, d) end
            display()
        end
        if button("open") then
            if mode ~= "closed" then mode = "closed" else
                mode, month, day = stored()
                if mode == "saved" then mode = "closed" end
                acknowledged, failed = false, false
                if mode == "entry" then fill("", "") end
            end
        elseif mode == "closed" then return
        elseif button("cancel") then
            mode = mode == "confirm" and "entry" or "closed"
            acknowledged, failed = false, false
        elseif mode == "entry" and (button("review") or button("edit")) then
            local ready = normalize()
            if ready and button("review") then mode = "confirm"; acknowledged = false end
        elseif mode == "confirm" and button("ack") then
            acknowledged, failed = not acknowledged, false
        elseif mode == "confirm" and acknowledged and button("submit") then
            local latest, m, d = stored()
            if latest == "saved" then mode, month, day = "closed", m, d
            elseif latest ~= "entry" then mode, failed = latest, false
            elseif host:try_write_save(slot, {1, month, day}) then mode, failed = "closed", false
            else failed = true end
        elseif mode == "entry" then
            local first, second = fields()
            if readyToReview == (first ~= "" and second ~= "") then return end
        else return end
        display()
    end

    profile:update(true)
    return profile
end

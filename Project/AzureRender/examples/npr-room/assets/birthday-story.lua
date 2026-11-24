function room_birthday_today(host, mainGroups)
    local profile = host:read_save("profile-birthday")
    if type(profile) ~= "table" or #profile ~= 3 or profile[1] ~= 1 then return false end
    local day = host:local_datetime():sub(1, 8)
    local year, month, date = tonumber(day:sub(1, 4)), tonumber(day:sub(5, 6)), tonumber(day:sub(7))
    local leap = year % 4 == 0 and (year % 100 ~= 0 or year % 400 == 0)
    local m, d = profile[2], profile[3]
    if m == 2 and d == 29 and not leap then m, d = 3, 1 end
    if m ~= month or d ~= date then return false end
    local history = host:read_save("room-unlocks")
    if type(history) ~= "table" or history[1] ~= 1 or type(history[2]) ~= "table" then return false end
    local episode = completed_room_main_episode(host, mainGroups)
    if episode == 31 or (day == "20260401" and episode >= 3) then return false end
    for _, group in ipairs(history[2]) do
        if group == "tutorial_01" then return true end
    end
    return false
end

function new_room_spoken_story(host, states, speeds, language, selectMotion, progress, routes)
    local dialogue = new_story_dialogue(host, speeds, language)
    local body = new_story_body(selectMotion, states, routes)
    local driver = {}
    function driver:begin(chapter)
        host:ui_visible("opening-story-input-mask", true)
        body:begin(chapter)
    end
    function driver:finish()
        dialogue:clear()
        body:finish()
        host:ui_visible("opening-story-input-mask", false)
        host:ui_visible("opening-story-next", false)
    end
    function driver:text(row) dialogue:show(row) end
    function driver:motion(row) body:row(row) end
    function driver:textReady() return dialogue:ready() end
    function driver:reveal() dialogue:fastForward() end

    local story = new_room_story(driver, progress)
    local playback = {}
    function playback:idle() return story:state() == "idle" end
    function playback:start(chapter) return story:start(chapter, 1, false, true) end
    function playback:update(dt, languageChanged)
        if languageChanged then dialogue:languageChanged() end
        dialogue:update(dt)
        local advance = host:pressed("opening-story-next") and "next" or nil
        story:update(dt, advance)
        local state = story:state()
        host:ui_visible("opening-story-next", state == "text" or state == "persist")
    end
    return playback
end

function new_birthday_story(host, config, speeds, language, selectMotion, mainGroups)
    local chapter = config.chapter
    local play = new_room_spoken_story(host, config.states, speeds, language, selectMotion,
                                       new_story_progress(host, {chapter}))
    return function(dt, available, languageChanged)
        if play:idle() and (not available or not host:pressed("room-voice-talk")
            or not room_birthday_today(host, mainGroups) or not play:start(chapter)) then return false end
        play:update(dt, languageChanged)
        return true
    end
end

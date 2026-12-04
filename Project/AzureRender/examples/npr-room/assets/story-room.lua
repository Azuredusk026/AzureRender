function new_story_room(host, chapters, tracks, speeds, labels, language, level, books, body, desk, camera, face, ...)
    local music = new_story_music(host, tracks, opening_room_music_sources)
    local noise = new_story_noise(host)
    local dialogue = new_story_dialogue(host, speeds, language)
    local presentation = {}
    local effects = {...}
    if opening_ambient then effects[#effects + 1] = new_story_ambient(host, opening_ambient) end
    if opening_end_credits then effects[#effects + 1] = new_story_ending(host, opening_end_credits) end
    if new_story_frame_hold then effects[#effects + 1] = new_story_frame_hold(host) end
    if opening_unstable_enabled then effects[#effects + 1] = new_story_unstable(host) end
    if new_story_scene_cues then
        local hasPanel = false
        for _, chapter in ipairs(chapters) do
            for _, row in ipairs(chapter.commands) do
                if row.command == "ScreenSharing_1_Play" or row.command == "ScreenSharing_1_End" then
                    hasPanel = true
                    break
                end
            end
            if hasPanel then break end
        end
        effects[#effects + 1] = new_story_scene_cues(host, hasPanel)
    end
    local focus
    local highlights = {TutorialFocusPomodoro = "opening-focus-clock",
        TutorialFocusTodo = "opening-focus-todo", TutorialFocusNote = "opening-focus-notes"}

    local function clearFocus()
        if not focus then return end
        host:ui_visible(focus.id, false)
        if labels["speaker-name"] then host:ui_visible("opening-room-facilities", false) end
        focus = nil
    end

    function presentation:begin(chapter, replay)
        if music.begin then music:begin(chapter) end
        host:ui_visible("opening-story-input-mask", true)
        if labels["speaker-name"] then
            host:ui_visible("opening-room-facilities", false)
            local kind = chapter.category or 0
            local main = (kind >= 1 and kind <= 3) or kind == 24 or (kind >= 50 and kind <= 56)
            host:ui_visible("opening-story-main-back", main)
            host:ui_visible("opening-story-main-offset", main)
            host:ui_visible("opening-story-normal-band", not main)
            host:ui_visible("opening-story-speaker", main)
            host:ui_visible("opening-story-speaker-name", chapter.group ~= "main_01")
            host:ui_visible("opening-story-unknown-name", chapter.group == "main_01")
        end
        if books then books:begin(chapter, replay) end
        if desk then desk:begin(chapter) end
        if body then body:begin(chapter) end
        noise:begin(chapter, replay)
        for _, effect in ipairs(effects) do effect:begin(chapter, replay) end
        if face then face:begin(chapter, replay) end
    end

    function presentation:motion(row)
        if body then body:row(row) end
        if face then face:expression(row) end
    end

    function presentation:update(dt)
        music:update(dt)
        noise:update(dt)
        for _, effect in ipairs(effects) do effect:update(dt) end
        if camera then camera:update(dt) end
        if face then
            face:voice(dialogue:speaking())
            face:update(dt)
        end
        if focus then focus.remaining = focus.remaining - dt end
    end

    function presentation:effect(row, delay)
        if books then books:effect(row) end
        if body and body.effect then body:effect(row) end
        if camera then camera:effect(row) end
        noise:effect(row, delay)
        local ready
        for _, effect in ipairs(effects) do
            local pending = effect:effect(row, delay)
            if pending then
                assert(not ready, "More than one story effect is waiting for the same command")
                ready = pending
            end
        end
        if row.command == "PlayBGM" or row.command == "TalkLogOnlyPlayBGM" then music:play(row.arguments) end
        if row.command == "ChangeVolumeBGM" then music:changeVolume(row.track, row.gain, row.seconds) end
        if ready then dialogue:clear() end
        local id = highlights[row.command]
        if not id then return ready end
        clearFocus()
        dialogue:clear()
        local active = {id = id, remaining = 3.5}
        focus = active
        if labels["speaker-name"] then host:ui_visible("opening-room-facilities", true) end
        host:ui_visible(id, true)
        return function()
            if focus ~= active then return true end
            if active.remaining > 1e-7 then return false end
            clearFocus()
            return true
        end
    end

    function presentation:finish(chapter, replay)
        clearFocus()
        host:ui_visible("opening-story-input-mask", false)
        if labels["speaker-name"] then
            host:ui_visible("opening-room-facilities", true)
            host:ui_visible("opening-story-main-back", false)
            host:ui_visible("opening-story-main-offset", false)
            host:ui_visible("opening-story-normal-band", true)
            host:ui_visible("opening-story-speaker", false)
        end
        if books then books:finish() end
        if body then body:finish() end
        music:finish()
        noise:finish()
        for _, effect in ipairs(effects) do effect:finish() end
        if camera then camera:finish() end
        if face then face:finish(chapter, replay) end
    end

    return new_story_player(host, chapters, dialogue, language, level, presentation, labels)
end

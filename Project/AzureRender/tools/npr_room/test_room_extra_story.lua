-- Reuse the installed progress, chapter player, captions, body selector and ledger.
local function exerciseExtraStories()
    local extra = datasets.chapters.extra
    assert(#extra == 3 and #room_main_groups == 36 and #room_story_chapters == 37)
    local host, voice, presentation = {}, {}, {}
    local saves, action, captions, visible, labels, language = {}, "", {}, {}, {}, "ZhHans"
    local attempt, readings, speeches, deny, level = 0, 0, 0, false, 37
    local expected, replay, index, recording
    local function roster(count)
        local rows = {"tutorial_01"}
        for i=1,count do rows[#rows+1] = room_main_groups[i] end
        return {1, rows, {"Jellyfish"}, {99}}
    end
    function host:read_save(slot) return saves[slot] end
    function host:try_write_save(slot, value)
        assert(slot == "room-unlocks" and value[3][1] == "Jellyfish" and value[4][1] == 99)
        attempt = attempt + 1
        if deny then return false end
        saves[slot] = value
        return true
    end
    function host:find(id) assert(id == "opening-story-voice"); return voice end
    function host:pressed(id) return id == action end
    function host:ui_visible(id, value) visible[id] = value end
    function host:ui_text(id, value)
        labels[id] = value
        if id == "opening-story-line" then captions[value] = true end
    end
    function voice:set(kind, field, value)
        assert(kind == "azure.audio-source" and field == "asset" and recording)
        assert(value == "assets:/" .. recording.asset)
        recording, speeches = nil, speeches + 1
    end
    function voice:try_audio_play() return false end
    function voice:audio_stop() end
    function voice:audio_playing() return false end
    local selected
    local driver = new_joined_story_body(function(key) selected = key end)
    function presentation:begin(chapter, log)
        assert(chapter == expected and log == replay)
        index, captions = 0, {}
        driver:begin(chapter)
    end
    function presentation:update() driver:update() end
    local function visit(row)
        index = index + 1
        assert(expected.commands[index] == row)
    end
    function presentation:motion(row)
        visit(row)
        assert(row.faceMotion < 0 or story_face_tracks.facial[tostring(row.faceMotion)])
        driver:row(row)
        if row.command == "Text" then assert(not recording); recording = row end
    end
    function presentation:effect(row)
        visit(row)
        if row.command == "PlayBGM" then assert(opening_tracks[row.arguments[1]])
        elseif row.command == "ChangeWindowView" then assert(row.arguments[2] == "1")
        else assert(row.command == "ChangeLayout" and expected.group == "extra_02") end
    end
    function presentation:finish(chapter, log, done)
        assert(done and expected == chapter and replay == log and not recording and index == #chapter.commands)
        for _, row in ipairs(chapter.commands) do
            if row.command == "Text" then assert(captions[row.translations[language]]) end
        end
        driver:finish()
        assert(selected == "idle")
        readings = readings + 1
    end
    local function player()
        local lang = function() return language end
        local dialogue = new_story_dialogue(host, opening_caption_speeds, lang)
        return new_story_player(host, room_story_chapters, dialogue, lang, function() return level end, presentation, {})
    end
    local active
    local function tick(name)
        action = name and "opening-story-" .. name or ""
        return active:update(1/12, true, false)
    end
    local function untilReached(check)
        for _=1,4000 do tick(); if check() then return end end
        error("extra chapter timeout")
    end
    local function progress() return new_story_progress(host, room_story_chapters) end
    local ledger = {1, {{"Aurora",14000}, {"City",14000}, {"Jellyfish",14000}}}
    saves["room-unlocks"] = roster(36)
    -- A grant in a separate slot does not satisfy the purchase condition.
    assert(not progress():nextChapter(level))
    for _, invalid in ipairs({{2, ledger[2]}, {1, {{"City", 1}}}, {1, {{"unknown", 1}}},
                              {1, {{"City", 14000}, {"City", 14000}}}}) do
        saves["room-purchases"] = invalid
        assert(not progress():nextChapter(level) and not progress():complete(extra[2]))
        assert(saves["room-purchases"] == invalid and attempt == 0)
    end
    saves["room-purchases"] = {1, {{"City", 14000}}}
    saves["room-unlocks"] = roster(1)
    local main = room_story_chapters[3]
    assert(progress():nextChapter(main.unlockLevel) == main)
    assert(progress():nextChapter(main.unlockLevel - 1) == extra[2])
    assert(not progress():canStart(extra[1],100,false) and not progress():canStart(extra[2],100,true))
    saves["room-unlocks"] = {2, {}, {}, {}}
    assert(not progress():nextChapter(100) and not progress():complete(extra[2]))
    assert(attempt == 0)
    for _, locale in ipairs({"ZhHans","ZhHant","En","Ja","Pt","Ko","Ru"}) do
        language, saves["room-unlocks"], saves["room-purchases"] = locale, roster(36), nil
        active = player()
        assert(not tick() and not visible["opening-story-start"])
        action = "ambient-purchase-confirm"
        active:update(1/12, true, false)
        saves["room-purchases"] = ledger
        for i, chapter in ipairs(extra) do
            expected, replay = chapter, false
            local original, before, writes = saves["room-unlocks"], readings, attempt
            assert(not tick() and visible["opening-story-start"] and labels["opening-story-start"] == chapter.title[language])
            assert(not progress():canStart(chapter,level,true))
            deny = true
            assert(tick("start"))
            untilReached(function() return attempt > writes end)
            assert(readings == before and saves["room-unlocks"] == original and progress():nextChapter(level) == chapter)
            deny = false
            tick("next")
            local committed = saves["room-unlocks"]
            assert(readings == before + 1 and #committed[2] == 37+i and committed[2][37+i] == chapter.group)
            assert(completed_room_main_episode(host, room_main_groups) == 36)
            assert(progress():canStart(chapter,level,true) and not progress():canStart(chapter,level,false))
            active, replay = player(), true
            tick("log")
            for _=1,6 do tick("log-next") end
            local button = "replay-" .. (37+i)
            assert(visible["opening-story-" .. button] and labels["opening-story-" .. button] == chapter.title[language])
            assert(tick(button))
            untilReached(function() return readings == before+2 end)
            assert(saves["room-purchases"] == ledger and saves["room-unlocks"] == committed and attempt == writes+2)
        end
        assert(not tick() and not visible["opening-story-start"])
        saves["room-purchases"] = nil
        assert(not progress():canStart(extra[1],level,true))
    end
    assert(speeches == 504 and readings == 42 and attempt == 42)
end
exerciseExtraStories()

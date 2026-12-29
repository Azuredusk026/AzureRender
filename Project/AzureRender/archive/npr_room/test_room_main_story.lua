-- Exercise the actual chapter picker, persistence, captions and body selector.
-- The memory host declines audio playback, exercising the source-duration fallback.
local function runCompleteStoryFixture()
    assert(#room_story_chapters == 37 and #room_main_groups == 36)
    local groups = room_main_groups
    assert(groups[33] == "main_33" and groups[34] == "later_01")
    assert(groups[35] == "later_02" and groups[36] == "later_03")
    local host, voice, display = {}, {}, {}
    local actions, captions, shown, labels = {}, {}, {}, {}
    local level, lang, action, selected, wanted, recording, mode
    local begun, ended, attempts, deny, spoken, bodyCount, readings = 0, 0, 0, false, 0, 0, 0
    local save
    local function prefix(last)
        local history = {"tutorial_01"}
        for i = 1, last do history[#history+1] = groups[i] end
        return {1, history, {"prior"}, {91}}
    end
    function host:read_save(key)
        if key == "room-unlocks" then return save end
    end
    function host:try_write_save(key, value)
        assert(key == "room-unlocks" and value[1] == 1 and value[3][1] == "prior" and value[4][1] == 91)
        attempts = attempts + 1
        if deny then return false end
        save = value
        return true
    end
    function host:pressed(name) return action == name end
    function host:ui_text(key, label)
        labels[key] = label
        if key == "opening-story-line" then
            assert(utf8.len(label))
            captions[label] = true
        end
    end
    function host:ui_visible(key, value) shown[key] = value end
    function host:find(id) assert(id=="opening-story-voice") return voice end
    function voice:set(kind, field, value)
        assert(kind == "azure.audio-source" and field == "asset")
        assert(recording and value == "assets:/" .. recording.asset)
        spoken = spoken + 1
        recording = nil
    end
    function voice:try_audio_play() return false end
    function voice:audio_stop() end
    function voice:audio_playing() return false end
    local body = new_joined_story_body(function(state)
        assert(type(state)=="string" and state~="")
        bodyCount = bodyCount + 1
    end)
    function display:begin(c, replay)
        assert(c == wanted and replay == mode)
        selected = c
        begun = begun + 1
        captions, actions = {}, {}
        body:begin(c)
    end
    function display:update() body:update() end
    function display:motion(row)
        assert(row.command=="Text")
        assert(row.faceMotion < 0 or story_face_tracks.facial[tostring(row.faceMotion)])
        assert(row.bodyMotion < 0 or joinedStoryMotions[tostring(row.bodyMotion)])
        assert(not recording and row.asset and row.frames > 0)
        recording = row
        body:row(row)
        actions[#actions+1] = row.row
    end
    function display:effect(row)
        if row.command == "PlayBGM" then
            assert(opening_tracks[row.arguments[1]])
        elseif row.command == "ChangeWindowView" then
            assert(row.arguments[1]=="Night")
        else
            assert(selected.group=="later_01" and row.command=="ChangeLayout" and row.arguments[1]=="Book_5")
        end
        body:effect(row)
        actions[#actions+1] = row.row
    end
    function display:finish(c, replay, done)
        assert(done and c == wanted and c == selected and replay == mode)
        assert(#actions==#c.commands and not recording)
        for i, row in ipairs(c.commands) do
            assert(actions[i]==row.row)
            if row.command == "Text" then assert(captions[row.translations[lang]]) end
        end
        body:finish()
        ended, readings = ended + 1, readings + 1
    end
    local getLanguage = function() return lang end
    local dialogue = new_story_dialogue(host, opening_caption_speeds, getLanguage)
    local function newPlayer()
        return new_story_player(host, room_story_chapters, dialogue, getLanguage,
                                function() return level end, display, {})
    end
    local player, progress
    local function tick(input)
        action = input and "opening-story-" .. input or ""
        return player:update(1/12, true, false)
    end
    local function untilEvent(check)
        for _ = 1, 3000 do
            tick()
            if check() then return end
        end
        error("chapter playback did not advance")
    end
    local ids = {35, 34, 36, 37}
    for _, language in ipairs({"ZhHans","ZhHant","En","Ja","Pt","Ko","Ru"}) do
        save, lang = prefix(32), language
        for ep = 33, 36 do
            wanted, mode = room_story_chapters[ep+1], false
            level = ep
            assert(wanted.episode==ep and wanted.unlockLevel==ep+1 and wanted.group==groups[ep])
            progress = new_story_progress(host, room_story_chapters)
            player = newPlayer()
            assert(not tick("start") and not shown["opening-story-start"] and not progress:nextChapter(level))
            assert(not progress:canStart(wanted,level,true))
            level = level+1
            tick()
            assert(shown["opening-story-start"] and labels["opening-story-start"]==wanted.title[lang])
            local writes, starts, visibleSave = attempts, begun, save
            deny = true
            assert(tick("start") and begun==starts+1)
            untilEvent(function() return attempts>writes end)
            assert(attempts==writes+1 and ended==starts and save==visibleSave and #save[2]==ep)
            assert(progress:nextChapter(level)==wanted and not progress:canStart(wanted,level,true))
            deny = false
            tick("next")
            assert(ended==starts+1 and attempts==writes+2 and #save[2]==ep+1 and save[2][ep+1]==wanted.group)
            assert(completed_room_main_episode(host,groups)==ep)
            progress = new_story_progress(host, room_story_chapters)
            assert(progress:canStart(wanted,level,true) and not progress:canStart(wanted,level,false))
            player, mode = newPlayer(), true
            tick("log")
            local page = math.ceil((ep+1)/6)
            for _ = 2, page do tick("log-next") end
            local replay = "replay-" .. ids[ep-32]
            assert(shown["opening-story-"..replay] and labels["opening-story-"..replay]==wanted.title[lang])
            local committed = save
            assert(tick(replay))
            untilEvent(function() return ended==starts+2 end)
            assert(attempts==writes+2 and committed==save)
        end
        assert(not progress:nextChapter(100))
    end
    assert(spoken==714 and readings==56 and attempts==56)
    -- An old session may have finished later_01 before episode 33 existed in the preview.
    save = prefix(32)
    save[2][#save[2]+1] = "later_01"
    assert(completed_room_main_episode(host, groups)==32)
    assert(progress:nextChapter(37).group=="main_33" and progress:canStart(room_story_chapters[35],37,true))
    save[2][#save[2]+1] = "main_33"
    assert(completed_room_main_episode(host,groups)==34 and progress:nextChapter(37).group=="later_02")
    assert(save[2][34]=="later_01" and save[2][35]=="main_33" and attempts==56)
    for _, bad in ipairs({false, 0, {2, {}, {}, {}}, {1, "not-a-list", {}, {}}, {1, {}, {}},
                          {1, {1}, {}, {}}, {1, {""}, {}, {}}, {1, {"main_01","main_01"}, {}, {}}}) do
        save = bad
        assert(not progress:nextChapter(100) and not progress:complete(room_story_chapters[34]) and attempts==56)
        assert(save==bad)
    end
    save=nil
    assert(progress:nextChapter(1).group=="tutorial_01" and attempts==56)
    assert(bodyCount == 518, "Unexpected number of body state changes")
end
runCompleteStoryFixture()

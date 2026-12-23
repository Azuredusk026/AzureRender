-- Run all seven episodes with deterministic lottery draws and the installed player.
local function exerciseConversationGate()
    local config = datasets.responses.smallTalk
    local chapters, host, voice, scene = config.chapters, {}, {}, {}
    local now, saves, key, fail = "20261222140000", {}, "", nil
    local score, selectIndex, rolls = 0, 1, 0
    local subtitles, expected, recording, locale, waitSave, command, effects
    local speeches, finishes = 0, 0
    local function lottery(count)
        if count then assert(selectIndex <= count); return selectIndex end
        rolls = rolls + 1
        return score / 100
    end
    function host:read_save(slot) return saves[slot] end
    function host:try_write_save(slot, value)
        assert(slot == "room-unlocks" or slot == "room-last-visit" or slot == "room-achievements")
        if slot == fail then waitSave = true; return false end
        saves[slot] = value
        return true
    end
    function host:local_datetime() return now end
    function host:pressed(action) return key == action end
    local actor, faceWrites = {}, 0
    function actor:set(kind, field, value)
        assert(kind == "azure.animator" and field == "expression")
        assert(value:find('"LookScale"', 1, true))
        faceWrites = faceWrites + 1
    end
    function host:find(id) return id == "opening-story-voice" and voice or actor end
    function host:ui_visible() end
    function host:ui_text(id, value)
        if id == "opening-story-line" then subtitles[value] = true end
    end
    function voice:set(kind, field, asset)
        assert(kind == "azure.audio-source" and field == "asset" and recording)
        assert(asset == "assets:/" .. recording.asset)
        recording, speeches = nil, speeches + 1
    end
    function voice:audio_stop() end
    function voice:try_audio_play() return false end
    function voice:audio_playing() return false end

    local body = new_joined_story_body(function() end)
    local face = new_story_face(host, story_face_tracks)
    function scene:begin(chapter, replay)
        assert(chapter == expected and not replay and chapter.category == 23)
        subtitles, command, effects = {}, 0, 0
        body:begin(chapter)
        face:begin(chapter, replay)
    end
    function scene:update(dt) body:update(); face:update(dt) end
    local function visit(row)
        repeat
            command = command + 1
            local step = expected.commands[command]
            if step == row then return end
            assert(step.command == "WaitForSeconds" or step.command == "SetDirectionDelaySeconds")
        until false
    end
    function scene:motion(row)
        visit(row)
        body:row(row)
        face:expression(row)
        if row.faceMotion >= 0 then assert(story_face_tracks.facial[tostring(row.faceMotion)]) end
        if row.command == "Text" then assert(not recording); recording = row end
    end
    function scene:effect(row, delay)
        visit(row)
        local prefix = expected.commands[command-1]
        assert(prefix.command == "SetDirectionDelaySeconds" and tonumber(prefix.arguments[1]) == delay)
        effects = effects + 1
    end
    function scene:finish(chapter, replay, done)
        assert(done and chapter == expected and not replay and not recording and command == #chapter.commands)
        assert(effects == (chapter == chapters[6] and 4 or 0))
        for _, row in ipairs(chapter.commands) do
            if row.command == "Text" then assert(subtitles[row.translations[locale]]) end
        end
        body:finish()
        face:finish(chapter, replay)
        finishes = finishes + 1
    end
    local function seed(n, previous)
        local history = {"tutorial_01"}
        for i=1,n do history[#history+1] = room_main_groups[i] end
        saves = {["room-unlocks"]={1,history,{"Jellyfish"},{99}}, ["room-last-visit"]=previous and {1,previous}}
        return history
    end
    local function gate()
        local g = new_room_conversation_gate(host, config, lottery)
        return g, new_story_progress(host, room_story_chapters, g)
    end
    local function choose(action)
        local g, progress = gate()
        key = action or ""
        return g:choose(function() return progress:history() end)
    end
    local click, before = "room-voice-talk", "20261221235959"
    seed(36)
    assert(not choose() and saves["room-last-visit"][2] == now and not choose())
    for _, corrupt in ipairs({{2,before},{1,"20260229120000"},{1,0},{1,"20261221246000"},{1,"20261322142300"}}) do
        saves["room-last-visit"] = corrupt
        assert(not choose() and saves["room-last-visit"] == corrupt)
    end
    for _, stamp in ipairs({"20261222000000","20261223150000"}) do
        seed(36,stamp)
        assert(not choose() and saves["room-last-visit"][2] == stamp)
    end
    seed(36,before)
    fail = "room-last-visit"
    assert(not choose() and saves["room-last-visit"][2] == before)
    fail = nil
    assert(choose() == chapters[3] and not choose())
    for _, stamp in ipairs({"20251225150000","20260401150000","20260301150000","20280229150000"}) do
        now = stamp
        seed(36,"20251001010000")
        saves["profile-birthday"] = {1,2,29}
        assert(not choose())
    end
    now = "20261222140000"
    for _, n in ipairs({30,31}) do seed(n,before); assert(not choose(click)) end
    seed(36,before)
    saves["room-unlocks"] = {1,{"tutorial_01","main_01","main_01"},{},{}}
    assert(not choose(click))
    seed(8,before)
    assert(not choose())
    seed(36,before)
    score = 51
    assert(not choose() and not choose(click))
    local selector = new_break_smalltalk_selector(host, config.rules, config.interval, lottery)
    local played = {main_09=true,main_01=true,smalltalk_01=true,smalltalk_03=true}
    rolls, score = 0, 4
    assert(not selector:choose(played,true,"GameStart"))
    assert(selector:choose(played,false) == "smalltalk_07" and rolls == 1)
    selector:started()
    selector:finished("smalltalk_07")
    now = "20261222140959"
    assert(not selector:choose(played,true) and rolls == 1)
    now = "20261222141000"
    selectIndex = 2
    assert(selector:choose(played,true) == "smalltalk_03")
    selectIndex = 1
    assert(selector:choose(played,false) == "smalltalk_01")
    assert(not selector:choose({later_03=true},false))
    score = 0
    assert(selector:choose({later_03=true},false) == "smalltalk_06")

    for _, language in ipairs({"ZhHans","ZhHant","En","Ja","Pt","Ko","Ru"}) do
        for i, chapter in ipairs(chapters) do
            locale, expected = language, chapter
            local seen = seed(36,i == 3 and before or nil)
            if i == 7 then seen[#seen+1] = "smalltalk_03" end
            selectIndex = ({1,2,1,3,4,5,6})[i]
            local g, progress = gate()
            assert(not progress:canStart(chapter,37,true) and not progress:canStart(chapter,37,false))
            assert(not progress:complete(chapter))
            local lang = function() return locale end
            local dialogue = new_story_dialogue(host, opening_caption_speeds, lang)
            local active = new_story_player(host, room_story_chapters, dialogue, lang, function() return 37 end, scene, {}, g)
            local function tick(action, available)
                key = action or ""
                return active:update(1/12,available ~= false,false)
            end
            local original, count = saves["room-unlocks"], finishes
            assert(not tick(click,false))
            assert(tick(i ~= 3 and click or ""))
            fail, waitSave = i <= 4 and "room-achievements" or "room-unlocks", false
            for _=1,4000 do tick(); if waitSave then break end end
            assert(waitSave and saves["room-unlocks"] == original and finishes == count)
            if i <= 4 then
                fail, waitSave = "room-unlocks", false
                tick("opening-story-next")
                assert(waitSave and saves["room-achievements"][2][1] == config.awards[chapter.group])
            end
            fail = nil
            tick("opening-story-next")
            local committed = saves["room-unlocks"]
            assert(finishes == count + 1 and committed[2][#seen+1] == chapter.group)
            assert(committed[3][1] == "Jellyfish" and committed[4][1] == 99)
            assert(not tick(click) and not progress:canStart(chapter,37,true))
            if i <= 4 then assert(#saves["room-achievements"][2] == 1) end
        end
    end
    assert(speeches == 315 and finishes == 49 and faceWrites > speeches)
    local gaze = story_gaze()
    gaze:select(1, 1, 2)
    assert(math.abs(gaze:update(.5) - (1-math.sqrt(.5))) < 1e-6)
    assert(gaze:update(.5) == 1)
    gaze:select(0, 1, 0)
    assert(math.abs(gaze:update(.5)-.25) < 1e-6)
    assert(not pcall(function() gaze:select(0,0,9) end))
end
exerciseConversationGate()

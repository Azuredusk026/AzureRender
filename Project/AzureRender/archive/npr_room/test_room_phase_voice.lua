-- Append to the generated controller to check the real selectors and timers.
-- The synthetic host declines audio. Each line must still complete on time.
do
    local hour, language, clicked, recording, caption, saved, writes, starts, state
    local emitters, visible = {}, {}
    local uncaptioned = 0
    local function emitter(name)
        local node = {}
        function node:set(component, field, value)
            assert(component == "azure.audio-source" and field == "asset")
            assert(not recording, "Overlapping dialogue")
            recording = value
        end
        function node:try_audio_play()
            starts = starts + 1
            return false
        end
        function node:audio_playing() return false end
        function node:audio_position() return 0 end
        function node:audio_stop() end
        emitters[name] = node
    end
    emitter("room-voice")
    emitter("room-timer-voice")
    self = {}
    function self:local_datetime() return string.format("20261223%02d0000", hour) end
    function self:find(id) return assert(emitters[id]) end
    function self:pressed(id) assert(id == "room-voice-talk") return clicked end
    function self:read_save(slot) assert(slot == "room-achievements") return saved end
    function self:try_write_save(slot, value)
        assert(slot == "room-achievements")
        writes, saved = writes + 1, value
        return true
    end
    function self:ui_text(id, text)
        assert(id == "room-voice-line" or id == "timer-voice-line")
        assert(type(text) == "string" and utf8.len(text))
        caption = text
    end
    function self:ui_visible(id, value) visible[id] = value end

    local function translate(text) return text[language] end
    local function move(name) state = name end
    local attempts, signals, restores = 0, 0, 0
    local function exercise(working, band, at, useEvents)
        local pools = working and work_responses or rest_responses
        local rows, expected = {}, 0
        for _, list in ipairs({pools.common, pools[band]}) do
            for _, line in ipairs(list) do
                assert(not rows[line[1]])
                rows[line[1]], expected = line, expected + 1
            end
        end
        hour = at
        local timer = new_timer_voice_action(timer_voice_program, move, translate)
        local motion
        local function play(line)
            motion = assert(timer_voice_program.motions[line.bodyMotion])
            assert(timer:playLine(line, "idle"))
            assert(not timer:playLine(line, "idle"))
            assert(state == motion.state)
            return true
        end
        local talk = new_room_voice(translate, play)
        local function step(dt, busy) return talk(dt, false, busy, false, working, not working) end
        for _ = 1, expected do
            attempts = attempts + 1
            recording, caption, starts, state, motion = nil, nil, 0, "idle", nil
            clicked = true
            assert(not step(0, true) and starts == 0 and not motion)
            assert(step(.01, false))
            if motion then
                assert(not timer:sourceAnimationEvent({[5]=2, [11]=motion.state}))
                assert(not timer:sourceAnimationEvent({[5]=1, [11]="wrong-state"}))
                assert(starts == 0)
                if useEvents then
                    assert(timer:sourceAnimationEvent({[5]=1, [11]=motion.state}))
                    assert(not timer:sourceAnimationEvent({[5]=1, [11]=motion.state}))
                    signals = signals + 1
                else
                    assert(timer:update(motion.cues[1] + .11, false) and starts == 0)
                    assert(timer:update(.02, false) and starts == 1)
                end
                assert(not step(.01, true))
            else
                assert(step(.01, false))
            end
            clicked = false
            local line = assert(rows[recording], "Missing, repeated or wrong time band")
            assert(starts == 1 and caption == line[2][language])
            local panel = motion and "timer-voice-caption" or "room-voice-caption"
            if caption == "" then
                assert(line.bodyMotion == 65 and band == "morning")
                uncaptioned = uncaptioned + 1
            end
            assert(visible[panel] == (caption ~= ""), "Wrong caption visibility")
            rows[recording] = nil
            local elapsed, busy = 0, true
            while busy and elapsed < 15 do
                local timed = timer:update(.05, false)
                busy = step(.05, timed) or timed
                elapsed = elapsed + .05
            end
            assert(not busy and state == "idle" and starts == 1 and not visible[panel])
            if motion then restores = restores + 1 end
        end
        assert(not next(rows))
    end

    for selected = 1, 7 do
        language, saved, writes = selected, nil, 0
        for _, at in ipairs({{6,"morning"}, {11,"noon"}, {17,"evening"}, {20,"night"}}) do
            exercise(true, at[2], at[1], true)
            exercise(false, at[2], at[1], true)
        end
        assert(writes == 2 and saved[1] == 1 and #saved[2] == 2)
        assert(saved[2][1] == "TALK_WORKING_COUNT" and saved[2][2] == "TALK_BREAKING_COUNT")
    end
    exercise(false, "morning", 10, false)
    exercise(false, "evening", 19, false)
    assert(signals == 35 and restores == 40 and attempts == (112 + 111) * 7 + 55)
    assert(writes == 2 and uncaptioned == 8)
end

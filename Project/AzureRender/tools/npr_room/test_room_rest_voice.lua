-- Execute with the installed data and controller. The synthetic audio service
-- exercises the recoverable failure path while the actual face mixer runs.
do
    local stamp, pressed, writes, slots, visible, labels = "20240229070000", {}, 0, {}, {}, {}
    local recording, starts, motions, faceUpdates, stops = nil, 0, {}, 0, 0
    local host, emitters, refusals = {}, {}, false
    self = host
    function host:find(id)
        if not emitters[id] then
            local source = {}
            function source:set(component, field, value)
                if field == "asset" then
                    assert(component == "azure.audio-source" and not recording)
                    recording = value
                else
                    assert(component == "azure.animator" and field == "expression")
                    if id == "heroine-face" and value:find('"morphs"', 1, true) then
                        faceUpdates = faceUpdates + 1
                    end
                end
            end
            function source:try_audio_play() starts = starts + 1; return false end
            function source:audio_playing() return false end
            function source:audio_position() return 0 end
            function source:audio_stop() stops = stops + 1 end
            emitters[id] = source
        end
        return emitters[id]
    end
    function host:local_datetime() return stamp end
    function host:read_save(slot) return slots[slot] end
    function host:try_write_save(slot, value)
        assert(slot == "room-self-talk")
        if refusals then return false end
        slots[slot], writes = value, writes + 1
        return true
    end
    function host:pressed(id) return pressed[id] end
    function host:ui_text(id, text) labels[id] = text end
    function host:ui_visible(id, value) visible[id] = value end

    local config, locale = self_talk_config, 3
    local function translate(values) return values[locale] end
    local function always(n) return n and 1 or 0 end
    local slot = "room-self-talk"
    local behavior = new_room_self_talk(self, config, translate, always)
    for i = 1, 7 do
        locale = i
        behavior:menu(true)
        assert(labels["self-talk-filter"]:find(config.labels.title[i], 1, true))
    end
    pressed["self-talk-filter"], refusals = true, true
    behavior:menu(false)
    assert(not slots[slot] and labels["self-talk-status"] == config.labels.error[locale])
    refusals = false
    behavior:menu(false)
    assert(slots[slot][2] == false and writes == 1)
    local restored = new_room_self_talk(self, config, translate, always)
    assert(not restored:take(true, false))
    stamp = "20240229070200"
    assert(not restored:take(true, false))
    slots[slot] = {2, false}
    restored:menu(false)
    assert(writes == 1 and slots[slot][1] == 2)
    slots[slot] = {1, false}
    restored:menu(false)
    assert(writes == 2 and slots[slot][2] == true)
    pressed["self-talk-filter"] = false
    local bank, episode = restored:take(true, false)
    assert(bank == "clock" and episode == 1)
    for minute = 3, 5 do
        stamp = "20240229070" .. minute .. "00"
        assert(restored:take(true, false) == "regular")
    end
    stamp = "20240229070600"
    assert(not restored:take(true, false))
    assert(not restored:take(false, false) and not restored:take(true, false))
    stamp = "20240301070100"
    assert(restored:take(true, false) == "clock")
    for _, item in ipairs({{2,1},{5,2},{10,3}}) do
        local clock = new_self_talk_clock(config.timing, always)
        clock:work(3600 * item[1]); clock:work(0)
        assert(not clock:take("20240229140500", true, true))
        bank, episode = clock:take("20240229141000", true, true)
        assert(bank == "worked" and episode == item[2])
    end

    local function test_voice(rows, regular)
        local face, index = new_story_face(self, idle_face_tracks), 0
        local source = {banks={fixture=rows}}
        function source:take(resting, busy)
            if not busy and pressed.auto then return "fixture", index end
        end
        local function move(state) motions[#motions+1] = state end
        local timer = new_timer_voice_action(timer_voice_program, move, translate)
        local function timed(line) return timer:playLine(line, "idle") end
        local talk = new_room_voice(translate, timed, face, source)
        local expected = {}
        for _, row in ipairs(rows) do expected[row[1]] = row end
        for i, row in ipairs(rows) do
            starts, recording, motions, index = 0, nil, {}, i
            pressed.auto, pressed["room-voice-talk"] = not regular, regular
            assert(talk(.01, true, false, false))
            pressed.auto, pressed["room-voice-talk"] = false, false
            if row.bodyMotion then
                local motion = assert(timer_voice_program.motions[row.bodyMotion])
                assert(motions[1] == motion.state)
                if not recording then
                    local signal = {[5]=row.animationCue, [11]=motion.state}
                    assert(timer:sourceAnimationEvent(signal))
                    assert(not timer:sourceAnimationEvent(signal))
                end
            end
            local busy, elapsed = true, 0
            while busy and elapsed < 20 do
                local timedActive = timer:update(.05, false)
                busy = talk(.05, true, timedActive, false) or timedActive
                elapsed = elapsed + .05
            end
            assert(not busy and starts == 1 and expected[recording], "missing response " .. tostring(recording))
            if not regular then assert(recording == row[1]) end
            expected[recording] = nil
            if row.bodyMotion then
                assert(motions[#motions] == "idle")
                if row.bodyMotion == 3 then assert(motions[2] == "story-motion-0") end
            end
            assert(not visible["timer-voice-caption"] and not visible["room-voice-caption"])
        end
        assert(not next(expected))
    end

    for i=1,7 do
        locale = i
        test_voice(responses, true)
        for _, bankRows in pairs(config.banks) do test_voice(bankRows, false) end
    end
    assert(faceUpdates > 588 and writes == 2)

    -- Interrupt before the event, during playback and on the return branch.
    local hand = assert(config.banks.morning[2])
    local motion = assert(timer_voice_program.motions[3])
    local signal = {[5]=hand.animationCue, [11]=motion.state}
    assert(hand.bodyMotion == 3 and not hand.speakBeforeMotion)
    for stage = 1, 3 do
        starts, recording, motions, stops = 0, nil, {}, 0
        local timer = new_timer_voice_action(timer_voice_program, function(key) motions[#motions+1]=key end, translate)
        local line = {asset=hand.asset, text=hand.text, seconds=hand.seconds, bodyMotion=3,
                      face=new_story_face(self, idle_face_tracks), faceMotion=hand.faceMotion,
                      animationCue=hand.animationCue, moveMouth=hand.moveMouth}
        assert(timer:playLine(line, "idle") and not timer:playLine(line, "idle"))
        assert(not timer:sourceAnimationEvent({[5]=line.animationCue, [11]="other"}))
        if stage == 2 then
            assert(timer:sourceAnimationEvent(signal) and timer:update(.05, false))
            assert(visible["timer-voice-caption"] and recording == hand.asset)
        elseif stage == 3 then
            -- No source callback. The timeout must not fire early or twice.
            assert(timer:update(motion.cues[1] + .10, false) and starts == 0)
            assert(timer:update(.03, false) and starts == 1)
            assert(not timer:sourceAnimationEvent(signal))
            for _ = 1, 400 do
                assert(timer:update(.05, false))
                if motions[#motions] == motion.releaseSignal then break end
            end
            assert(motions[#motions] == motion.releaseSignal and not visible["timer-voice-caption"])
        end
        assert(not timer:trigger("work", false, 1, 2, true, false, "work", true))
        assert(motions[#motions] == "work" and not visible["timer-voice-caption"])
        assert(not timer:sourceAnimationEvent(signal) and not timer:update(5, false))
        assert(stops == (stage == 2 and 1 or 0) and starts == (stage == 1 and 0 or 1))
    end
end

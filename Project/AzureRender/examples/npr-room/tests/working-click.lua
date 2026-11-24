local function line(key) return {key, key, .1, 0, 0} end
responses = {line("idle")}
work_responses = {common = {line("generalA"), line("generalB")}}
for _, band in ipairs({"morning", "noon", "evening", "night"}) do work_responses[band] = {line(band)} end
local hour, pressed, current, active = 6, true, nil, true
local source = {
    set = function(_, _, _, clip) current = clip end,
    try_audio_play = function() return true end,
    audio_playing = function() return false end,
    audio_position = function() return 1 end,
}
self = {
    find = function() return source end,
    local_datetime = function() return string.format("20261125%02d0000", hour) end,
    pressed = function() return pressed end,
    ui_visible = function(_, id, value) if id == "room-voice-talk" then active = value end end,
    ui_text = function() end,
}
for _, trial in ipairs({{5,"night"}, {6,"morning"}, {10,"morning"}, {11,"noon"}, {16,"noon"},
                        {17,"evening"}, {19,"evening"}, {20,"night"}}) do
    hour = trial[1]
    local step = new_room_voice()
    local used = {}
    for i = 1, 3 do
        current, pressed = nil, true
        step(.25, false, false, false, true)
        assert(active and current and not used[current], "Expected one unused working response")
        used[current], pressed = true, false
        step(.25, false, false, false, true)
        step(.25, false, false, false, true)
    end
    assert(used.generalA and used.generalB and used[trial[2]])
end
rest_responses = {common = {line("rest-general")}, noon = {line("rest-noon")}, night = {line("rest-night")}}
for _, trial in ipairs({{12, "rest-noon"}, {21, "rest-night"}, {8, nil}}) do
    hour = trial[1]
    local step = new_room_voice()
    local used = {}
    for index = 1, (trial[2] and 2 or 1) do
        current, pressed = nil, true
        step(.25, false, false, false, false, true)
        assert(current and not used[current], "Expected an unused break response")
        used[current], pressed = true, false
        step(.25, false, false, false, false, true)
        step(.25, false, false, false, false, true)
    end
    assert(used["rest-general"] and (not trial[2] or used[trial[2]]))
end

hour, pressed, current = 8, true, nil
rest_responses = {common = {}, morning = {{ "yawn", "words", 1.5, bodyMotion = 72, animationCue = 1 }}}
local selected
local step = new_room_voice(nil, function(line) selected = line; return true end)
assert(step(0, false, false, false, false, true))
assert(selected and selected.bodyMotion == 72 and selected.animationCue == 1 and selected.asset == "yawn")
assert(selected.seconds == 1.5 and selected.text == "words" and current == nil)

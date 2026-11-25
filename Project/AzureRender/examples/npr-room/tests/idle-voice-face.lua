local talking, started, motion, finished, advances = false, 0, nil, 0, 0
local pressed, sound = true, false
local audio = {set=function() end, try_audio_play=function() sound=true; return true end,
               audio_playing=function() return sound end, audio_position=function() return 9 end}
self = {find=function() return audio end, pressed=function() return pressed end,
        ui_visible=function() end, ui_text=function() end}
responses = {{"sample.ogg", "sample", 2, .3, 1, faceMotion=7, moveMouth=true}}
local face = {
    begin=function() started=started+1 end,
    expression=function(_, row) motion=row.faceMotion end,
    voice=function(_, value) talking=value end,
    finish=function() finished=finished+1 end,
    update=function() advances=advances+1 end,
}
local step = new_room_voice(nil, nil, face)
step(.1, true)
assert(started == 1 and motion == 7 and not talking, "Source expression must start before delayed voice playback")
pressed=false
step(.3, true)
assert(talking, "Mouth requires actual playback")
sound=false
step(.1, true)
assert(not talking and finished == 0)
step(1, true)
assert(finished == 1 and advances > 0)

audio.try_audio_play = function() return false end
pressed=true
step(.31, true)
assert(started == 2 and not talking)
pressed=false
step(2, true)
step(1, true)
assert(finished == 2, "An unavailable voice must retain the caption until the original duration and hold elapse")

responses[1].moveMouth = false
audio.try_audio_play = function() sound=true; return true end
pressed=true
step(.31, true)
assert(sound and not talking, "A row with mouth movement disabled must retain a silent mouth")

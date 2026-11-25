-- Spoken chapters and ordinary replies share the character's persistent additive layer.
function new_spoken_chapter_performance(host, settings, idleTracks)
    local clock, updated, playing = 0, false, false
    local tracks = settings.tracks
    if idleTracks then
        assert(#tracks.keys == #idleTracks.keys and tracks.prefix == idleTracks.prefix)
        for index, key in ipairs(tracks.keys) do assert(key == idleTracks.keys[index]) end
        for number, track in pairs(idleTracks.facial) do
            if not tracks.facial[number] then tracks.facial[number] = track end
        end
    end
    tracks.clockSeconds = function() return clock end
    tracks.persistentNeutral = true
    local face = new_story_face(host, tracks)
    face:begin({category=0},false)
    face:finish()
    local advance = face.update
    function face:update(dt)
        if updated then return end
        advance(self, dt)
        updated = true
    end

    local performance = {idleFace = face}
    function performance:tick(dt)
        clock = clock + dt
        updated = false
    end
    function performance:begin(chapter)
        playing = chapter.group == settings.group
        if playing then face:begin(chapter, false) end
    end
    function performance:motion(row)
        if playing then
            local look = assert(settings.look[tostring(row.row)])
            face:expression({faceMotion=row.faceMotion,look=look})
        end
    end
    function performance:finish()
        if playing then face:finish() end
        playing = false
    end
    function performance:update(dt, speaking)
        if playing then
            face:voice(speaking)
            face:update(dt)
        end
    end
    return performance
end

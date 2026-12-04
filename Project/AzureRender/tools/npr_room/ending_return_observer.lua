local elapsed, nextWrite = 0, 0
local source, endingMusic, camera, head
local nodes, peak = {}, {}
local holdSeen, musicSeen = false, false
local positionAtStart, rotationAtStart, maxExcursion

function init()
    source = assert(self:find("opening-story-frame-hold"))
    endingMusic = assert(self:find("opening-story-music"))
    camera = assert(self:find(endingReturnCamera))
    head = assert(self:find("heroine-body"))
    positionAtStart = camera:get("azure.transform", "translation")
    rotationAtStart = camera:get("azure.transform", "rotation")
    maxExcursion = 0
    for index, pair in ipairs(endingReturnEffects) do
        nodes[index] = {assert(self:find(pair[1])), pair[2], pair[2] == "azure.screen-noise" and "opacity" or "ratio"}
        peak[index] = 0
    end
end

function update(dt)
    elapsed = elapsed + dt
    local values = {}
    for index, item in ipairs(nodes) do
        values[index] = item[1]:get(item[2], item[3])
        peak[index] = math.max(peak[index], math.abs(values[index]))
    end
    local held = source:get("azure.screen-frame-hold", "active")
    holdSeen = holdSeen or held
    local playing = endingMusic:audio_playing()
    musicSeen = musicSeen or (playing and endingMusic:get("azure.audio-source", "asset") == endingReturnMusic)
    local position = camera:get("azure.transform", "translation")
    local rotation = camera:get("azure.transform", "rotation")
    local delta = math.sqrt((position[1] - positionAtStart[1]) ^ 2
                          + (position[2] - positionAtStart[2]) ^ 2
                          + (position[3] - positionAtStart[3]) ^ 2)
    maxExcursion = math.max(maxExcursion, delta)
    if elapsed >= nextWrite then
        if self:try_write_save("main32-ending-return-observation",
                               {1, elapsed, values, peak, held, holdSeen, playing, musicSeen,
                                positionAtStart, rotationAtStart, position, rotation, maxExcursion,
                                head:get("azure.animator", "state")}) then
            nextWrite = elapsed + .25
        end
    end
end

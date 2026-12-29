local time, nextWrite = 0, 0
local camera, voice, direction, body
local feedback, events, prior = {}, {}, {}
local ratios = {}
local hold

local function watchAudio(node, key)
    if not node then return false, 0 end
    local asset = node:get("azure.audio-source", "asset")
    local playing = node:audio_playing()
    local cursor = playing and node:audio_position() or 0
    local last = prior[key]
    if asset ~= (last and last.asset) or playing ~= (last and last.playing) then
        if last and last.record then last.record[5] = time end
        local record
        if playing then
            record = {time, key, asset or "", cursor, false}
            events[#events + 1] = record
        end
        last = {asset = asset, playing = playing, record = record}
        prior[key] = last
        nextWrite = time
    end
    if last and last.record then last.record[4] = math.max(last.record[4], cursor) end
    return playing, cursor
end

function init()
    camera = assert(self:find(jointCameraNode))
    voice = assert(self:find("opening-story-voice"))
    direction = assert(self:find("opening-story-music"))
    body = assert(self:find("heroine-body"))
    hold = assert(self:find("opening-story-frame-hold"))
    for _, node in ipairs(jointFeedbackNodes) do
        feedback[#feedback + 1] = {node, assert(self:find(node))}
    end
    for index, reference in ipairs(jointEffects) do
        ratios[index] = {assert(self:find(reference[1])), reference[2],
                         reference[2] == "azure.screen-noise" and "opacity" or "ratio"}
    end
end

function update(dt)
    time = time + dt
    watchAudio(voice, "story-voice")
    local directionPlaying = watchAudio(direction, "story-direction")
    local playing = {}
    for index, item in ipairs(feedback) do
        local active, cursor = watchAudio(item[2], item[1])
        playing[index] = {item[1], active, cursor}
    end
    if time < nextWrite then return end
    local effects = {}
    for index, item in ipairs(ratios) do
        effects[index] = item[1]:get(item[2], item[3])
    end
    local published = self:try_write_save("joint-room-observation", {
        1, time, camera:get("azure.transform", "translation"), camera:get("azure.transform", "rotation"),
        body:get("azure.animator", "state"), events, directionPlaying, playing, effects,
        hold:get("azure.screen-frame-hold", "active"),
    })
    if published then nextWrite = time + .25 end
end

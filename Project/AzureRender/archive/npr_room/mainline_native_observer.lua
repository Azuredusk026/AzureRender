local duration = 0
local frames, groups, audio = {}, {}, {}
local source, endingMusic, nodes, camera, initialPosition
local ratioPeaks, effectsActive, cameraExcursion = {}, false, 0
local holdStarted, groupStarted, groupPeak, strongestMismatch
local lastAsset, lastPlaying, lastOffset
local retired = false

local function publish()
    local report = {1, frames, groups, audio}
    if observationCameraNode then
        report[5], report[6] = ratioPeaks, cameraExcursion
    end
    assert(self:try_write_save(observationSlot, report))
end

function init()
    source = assert(self:find("opening-story-frame-hold"))
    endingMusic = assert(self:find("opening-story-music"))
    nodes = {}
    for i, pair in ipairs(observationNodes) do
        nodes[i] = {assert(self:find(pair[1])), pair[2], pair[2] == "azure.screen-noise" and "opacity" or "ratio"}
        ratioPeaks[i] = 0
    end
    if observeEnding then
        camera = assert(self:find(observationCameraNode))
        initialPosition = camera:get("azure.transform", "translation")
    end
end

function update(dt)
    duration = duration + dt
    local changed = false
    local held = source:get("azure.screen-frame-hold", "active")
    if held and not holdStarted then
        holdStarted = duration
    elseif not held and holdStarted then
        frames[#frames + 1] = {holdStarted, duration - holdStarted}
        holdStarted, changed = nil, true
    end
    if observeDisturbance then
        local values = {}
        for _, entry in ipairs(nodes) do values[#values + 1] = entry[1]:get(entry[2], "unstable") end
        local minimum, maximum = math.min(table.unpack(values)), math.max(table.unpack(values))
        if maximum > 1e-6 then
            if not groupStarted then groupStarted, groupPeak, strongestMismatch = duration, maximum, 0 end
            groupPeak = math.max(groupPeak, maximum)
            strongestMismatch = math.max(strongestMismatch, maximum - minimum)
        elseif groupStarted then
            groups[#groups + 1] = {groupStarted, duration - groupStarted, groupPeak, strongestMismatch, values}
            groupStarted, changed = nil, true
        end
    end
    local active = false
    for i, entry in ipairs(nodes) do
        local ratio = math.abs(entry[1]:get(entry[2], entry[3]))
        ratioPeaks[i] = math.max(ratioPeaks[i], ratio)
        active = active or ratio > 1e-5
    end
    if active ~= effectsActive then effectsActive, changed = active, true end
    if observeEnding then
        local position = camera:get("azure.transform", "translation")
        local distance = math.sqrt((position[1] - initialPosition[1]) ^ 2
            + (position[2] - initialPosition[2]) ^ 2 + (position[3] - initialPosition[3]) ^ 2)
        if distance > cameraExcursion + .001 then cameraExcursion, changed = distance, true end
        local asset = endingMusic:get("azure.audio-source", "asset")
        local playing = endingMusic:audio_playing()
        local offset = endingMusic:get("azure.audio-source", "startOffsetSeconds")
        if asset == endingTrack and (asset ~= lastAsset or playing ~= lastPlaying or offset ~= lastOffset) then
            audio[#audio + 1] = {duration, asset, playing, offset, endingMusic:audio_position(),
                                 endingMusic:get("azure.audio-source", "volume"), endingMusic:get("azure.audio-source", "loop")}
            changed = true
        end
        if asset == endingTrack and playing and offset == 0 and not retired
            and endingMusic:audio_position() > 6 and endingMusic:get("azure.audio-source", "volume") < .6 then
            audio[#audio + 1] = {duration, asset, playing, offset, endingMusic:audio_position(),
                                 endingMusic:get("azure.audio-source", "volume"), endingMusic:get("azure.audio-source", "loop")}
            retired, changed = true, true
        end
        lastAsset, lastPlaying, lastOffset = asset, playing, offset
    end
    if changed then publish() end
end

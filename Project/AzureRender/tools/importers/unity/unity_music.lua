-- Streaming transport for the mounted project catalog.
local data = datasets.canvas.music
local sourceType = "azure.audio-source"
local index, page, progress = 1, 1, 0
local playing, paused, muted, shuffle, repeatOne = false, false, false, false, false

local function source()
    return assert(self:find(data.node))
end

local function icon(button, sprite)
    self:ui_image(button .. "-graphic", data.icons[sprite])
end

local function drawPage(nextPage)
    page = (nextPage - 1) % math.ceil(#data.tracks / data.pageSize) + 1
    for i = 1, #data.tracks do
        self:ui_visible("unity-track-" .. i, 1 + (i - 1) // data.pageSize == page)
        self:ui_class("unity-track-" .. i, "selected", i == index)
    end
end

local function showTrack()
    local track = data.tracks[index]
    self:ui_text(data.title, track.title)
    self:ui_text(data.artist, track.artist)
    icon(data.play, playing and "pause" or "play")
    drawPage(1 + (index - 1) // data.pageSize)
end

local function setMuted(value)
    muted = value
    if datasets.canvas.mixer then source():set("azure.audio-mix", "muted", muted)
    else source():set(sourceType, "volume", muted and 0 or data.volume) end
    icon(data.mute, muted and "muted" or "audible")
end

local function startTrack(i)
    local audio = source()
    audio:audio_stop()
    index = (i - 1) % #data.tracks + 1
    local track = data.tracks[index]
    audio:set(sourceType, "asset", track.asset)
    playing, paused = audio:try_audio_play(), false
    showTrack()
    if not playing then
        self:ui_text(data.artist, data.failure[datasets.canvas.locale] or data.failure.en)
    elseif datasets.canvas.account and Account.profile.get("playlist/asset") ~= track.asset then
        Account.profile.preference("playlist/asset",track.asset)
    end
end

local function nextTrack()
    if shuffle and #data.tracks > 1 then return index + math.random(1, #data.tracks - 1) end
    return index + 1
end

local function togglePlay()
    local audio = source()
    if not playing and not paused then
        startTrack(index)
    else
        paused, playing = playing, paused
        audio:audio_pause(paused)
        icon(data.play, playing and "pause" or "play")
    end
end

local suspended,openingFade=false,nil
function playlistSuspend(active,opening)
    if active and opening then
        local audio=source()
        local volume=audio:get(sourceType,"volume")
        openingFade=audio:get(sourceType,"gainFadeMs")
        audio:set(sourceType,"gainFadeMs",0)
        audio:set(sourceType,"volume",0)
        startTrack(opening.track)
        audio:set(sourceType,"gainFadeMs",opening.fadeMs)
        audio:set(sourceType,"volume",volume)
    elseif not active and openingFade then
        local audio=source()
        audio:set(sourceType,"gainFadeMs",openingFade)
        openingFade=nil
    elseif active and not suspended then
        suspended=playing
        if suspended then togglePlay() end
    elseif not active and suspended then
        suspended=false
        if paused then togglePlay() end
    end
end

-- Changing the native loop flag invalidates the sound handle. Let the same
-- stream continue when the tutorial ends, even in the middle of a track.
function playlistOpeningStep()
    if openingFade and playing and not source():audio_playing() then startTrack(index) end
end

function playlistItem(item)
    if item.op == "track" then startTrack(item.value)
    elseif item.op == "page" then drawPage(page + item.value) end
end

function playlistInit()
    if datasets.canvas.account then
        local saved = Account.profile
        for i,track in ipairs(data.tracks) do
            if track.asset == saved.get("playlist/asset") then index = i end
        end
        shuffle = saved.get("playlist/shuffle") == true
        repeatOne = saved.get("playlist/repeat") == true
        setMuted(saved.get("playlist/muted") == true)
    end
    icon(data.loop, repeatOne and "repeatOn" or "repeatOff")
    icon(data.shuffle, shuffle and "shuffleOn" or "shuffleOff")
    showTrack()
end

function playlistStep(clicked)
    if clicked(data.play) then togglePlay()
    elseif clicked(data.next) then startTrack(nextTrack())
    elseif clicked(data.previous) then startTrack(index - 1)
    elseif clicked(data.mute) then
        if not datasets.canvas.account or Account.profile.preference("playlist/muted",not muted) then
            setMuted(not muted)
        end
    elseif clicked(data.shuffle) then
        if datasets.canvas.account and not Account.profile.preference("playlist/shuffle",not shuffle) then return end
        shuffle = not shuffle
        icon(data.shuffle, shuffle and "shuffleOn" or "shuffleOff")
    elseif clicked(data.loop) then
        if datasets.canvas.account and not Account.profile.preference("playlist/repeat",not repeatOne) then return end
        repeatOne = not repeatOne
        icon(data.loop, repeatOne and "repeatOn" or "repeatOff")
    elseif playing and not source():audio_playing() then
        startTrack(repeatOne and index or nextTrack())
    end
    local percent = math.min(100, math.ceil(100 * source():audio_position() / data.tracks[index].seconds))
    if progress ~= percent then
        if progress > 0 then self:ui_class(data.progress, "progress-" .. progress, false) end
        progress = percent
        if progress > 0 then self:ui_class(data.progress, "progress-" .. progress, true) end
    end
end

-- One instance per azure.script entity. Game data enters through a v2 .azlualibs table.
local story, nodes, variables, variableNames, slot, choiceSlots
local current, elapsed, revealed, automatic, previous, originTime, originRevealed
local shown, choices, lastCommands, audioSources, started = {}, {}, nil, {}, false
local status, frozen = "", false

local function number(v, low, high)
    return type(v) == "number" and v >= low and v <= high
end

local function copy(row)
    local out = {}
    for i, value in ipairs(row) do out[i] = value end
    return out
end

local function identity(row)
    if row[1] == "pose" or row[1] == "light" then return row[1] .. ":" .. tostring(row[2]) end
    return row[1]
end

local function same(a, b)
    if not a or #a ~= #b then return false end
    for i, row in ipairs(a) do
        if #row ~= #b[i] then return false end
        for j, value in ipairs(row) do if value ~= b[i][j] then return false end end
    end
    return true
end

local function interpolate(a, b, f)
    if f <= 0 then return copy(a) end
    if f >= 1 then return copy(b) end
    local row = copy(b)
    local first = (b[1] == "pose" or b[1] == "light") and 3 or 2
    for j = first, #b do
        if b[1] == "pose" and j == 7 then row[j] = a[j]
        else row[j] = a[j] + (b[j] - a[j]) * f end
    end
    return row
end

local function smooth(x)
    x = math.min(1, math.max(0, x))
    return x * x * (3 - 2 * x)
end

local function prefixEnds(text)
    local ends = {}
    for i = 1, #text do
        local byte = string.byte(text, i + 1)
        if not byte or byte < 128 or byte >= 192 then ends[#ends+1] = i end
    end
    return ends
end

local function textCount(node, seconds, full)
    if full then return #node.ends end
    return math.min(#node.ends, math.floor(seconds * (story.charactersPerSecond or 32)))
end

-- Each time sample starts from its authored preset. Frame rate and seek history
-- cannot accumulate drift in sprite poses, camera position, or color grading.
local function sample(node, seconds, full)
    local rows, indices = {{"reset"}}, {}
    for _, row in ipairs(story.presets[node.preset]) do
        if row[1] ~= "reset" then
            rows[#rows+1] = copy(row)
            indices[identity(row)] = #rows
        end
    end
    for _, track in ipairs(node.tracks or {}) do
        if seconds >= track.start then
            local fraction = (seconds - track.start) / (track["end"] - track.start)
            if track.ease == "smooth" then fraction = smooth(fraction) end
            rows[indices[identity(track.to)]] = interpolate(track.from, track.to, fraction)
        end
    end
    local mouth = node.mouth
    if mouth and textCount(node,seconds,full) < #node.ends and seconds % mouth.period >= mouth.period * .5 then
        rows[indices["pose:" .. mouth.item]][7] = mouth.variant
    end
    local blink = node.blink
    if blink and seconds % blink.period >= blink.period - blink.closedFor then
        rows[indices["pose:" .. blink.item]][7] = blink.variant
    end
    return rows
end

local function effect(key, value)
    if shown[key] == value then return end
    shown[key] = value
    if type(value) == "boolean" then self:ui_visible(key, value) else self:ui_text(key, value) end
end

local function available(choice)
    for k, value in pairs(choice.when or {}) do if variables[k] ~= value then return false end end
    return true
end

local function display()
    local rows = sample(current, elapsed, revealed)
    if previous and elapsed < (current.transition or 0) then
        local before = {}
        for _, row in ipairs(sample(previous, originTime, originRevealed)) do before[identity(row)] = row end
        local ratio = smooth(elapsed / current.transition)
        for i = 2, #rows do
            local start = before[identity(rows[i])]
            if start then rows[i] = interpolate(start, rows[i], ratio) end
        end
    end
    if not same(lastCommands, rows) then self:ui_layers(rows); lastCommands = rows end
    local count = textCount(current, elapsed, revealed)
    effect("vn-speaker", current.speaker)
    effect("vn-text", string.sub(current.text, 1, current.ends[count] or 0))
    if shown.auto ~= automatic then
        shown.auto = automatic
        self:ui_class("vn-auto", "active", automatic)
    end
    choices = {}
    if count == #current.ends then
        for _, choice in ipairs(current.choices or {}) do
            if available(choice) then choices[#choices+1] = choice end
        end
    end
    local feedback = status
    if feedback == "" and count == #current.ends and #choices == 0 and not current.next then
        feedback = (story.messages or {}).ending or "End. Continue to restart."
    end
    effect("vn-status", feedback)
    for i = 1,choiceSlots do
        local id = "vn-choice-" .. i
        if shown[id .. "-visible"] ~= (choices[i] ~= nil) then
            shown[id .. "-visible"] = choices[i] ~= nil
            self:ui_visible(id, choices[i] ~= nil)
        end
        if choices[i] then effect(id, choices[i].text) end
    end
end

local function message(key, fallback)
    return (story.messages or {})[key] or fallback
end

local function setValues(update)
    for k,v in pairs(update or {}) do variables[k] = v end
end

local function sound(node)
    local wanted = {}
    for _, cue in ipairs(node.audio or {}) do wanted[cue.entity] = cue end
    for id, record in pairs(audioSources) do
        if not wanted[id] and record.stop == nil then
            record.handle:set("azure.audio-source", "gainFadeMs", math.floor(record.fade*1000+.5))
            record.handle:set("azure.audio-source", "volume", 0)
            record.stop = record.fade
        end
    end
    for _, cue in ipairs(node.audio or {}) do
        local record = audioSources[cue.entity]
        local source = record and record.handle or self:find(cue.entity)
        if source and source:has("azure.audio-source") then
            local fade = cue.fadeSeconds or 0
            if not record and fade > 0 then source:set("azure.audio-source","volume",0) end
            if not source:audio_playing() and not source:try_audio_play() then
                status = message("audioUnavailable","Audio unavailable")
            end
            source:set("azure.audio-source","gainFadeMs",math.floor(fade*1000+.5))
            source:set("azure.audio-source","volume",cue.volume)
            audioSources[cue.entity] = {handle=source, fade=fade}
        else status = message("audioUnavailable","Audio unavailable") end
    end
end

local function enter(id, restart)
    previous, originTime, originRevealed = current, elapsed, revealed
    if restart then
        previous, variables, automatic = nil, {}, false
        setValues(story.variables)
    end
    current, elapsed, revealed, status = nodes[id], 0, false, ""
    setValues(current.set)
    if started then sound(current) end
    display()
end

local function writeSlot()
    local values = {}
    for i,k in ipairs(variableNames) do values[i] = {k, variables[k]} end
    local state = {1,story.id,story.revision,current.id,elapsed,revealed,automatic,values,
                   previous and previous.id or "",originTime or 0,originRevealed or false}
    if self:try_write_save(slot,state) then status = message("saved","Saved")
    else status = message("saveFailed","Save failed") end
end

local function restore()
    local state = self:read_save(slot)
    if type(state) ~= "table" or #state ~= 11 or state[1] ~= 1 or state[2] ~= story.id or state[3] ~= story.revision
       or not nodes[state[4]] or not number(state[5],0,86400) or type(state[6]) ~= "boolean"
       or type(state[7]) ~= "boolean" or type(state[8]) ~= "table" or #state[8] ~= #variableNames
       or (state[9] ~= "" and not nodes[state[9]]) or not number(state[10],0,86400)
       or type(state[11]) ~= "boolean" then
        status = message("loadFailed","No compatible save")
        return
    end
    local patch = {}
    for i,k in ipairs(variableNames) do
        local pair = state[8][i]
        if type(pair) ~= "table" or #pair ~= 2 or pair[1] ~= k or type(pair[2]) ~= type(story.variables[k]) then
            status = message("loadFailed","No compatible save")
            return
        end
        patch[k] = pair[2]
    end
    current, elapsed, revealed, automatic, variables = nodes[state[4]],state[5],state[6],state[7],patch
    previous, originTime, originRevealed = nodes[state[9]],state[10],state[11]
    status = message("loaded","Loaded")
    sound(current)
end

local function validateValues(values)
    for key,v in pairs(values or {}) do
        assert(type(v) == type((story.variables or {})[key]), "Unknown variable or wrong type: " .. key)
    end
end

local function validate()
    assert(type(story)=="table" and type(story.id)=="string" and #story.id>0 and number(story.revision,1,2147483647)
           and math.floor(story.revision)==story.revision, "Invalid story identity")
    slot = story.saveSlot or "visual-novel"
    assert(type(slot)=="string" and #slot <= 64 and slot:match("^[a-z0-9_-]+$"), "Invalid story save slot")
    assert(number(story.charactersPerSecond or 32,.1,1000), "Invalid typewriter speed")
    variableNames, nodes, choiceSlots = {}, {}, 0
    for name,value in pairs(story.variables or {}) do
        assert(type(value)=="boolean" or type(value)=="string" or type(value)=="number","Expected scalar story variable")
        variableNames[#variableNames+1] = name
    end
    table.sort(variableNames)
    for _,node in ipairs(story.nodes) do
        assert(type(node.id)=="string" and #node.id>0 and not nodes[node.id],"Duplicate or empty story node")
        assert(type(node.speaker)=="string" and type(node.text)=="string" and number(node.duration,0,86400),"Invalid story line")
        assert(number(node.transition or 0,0,86400),"Invalid preset transition")
        local preset = story.presets[node.preset]
        assert(type(preset)=="table" and #preset>0 and #preset<320,"Missing or oversized visual preset")
        local keys = {}
        for i,row in ipairs(preset) do
            local k = identity(row)
            assert(not keys[k] and (row[1]~="reset" or i==1),"Duplicate preset command or misplaced reset")
            keys[k] = row
        end
        for _,track in ipairs(node.tracks or {}) do
            local target = keys[identity(track.to)]
            assert(target and target[1]~="reset" and #target==#track.to and #track.to==#track.from
                   and identity(track.from)==identity(track.to),"Unknown tween target")
            assert(number(track.start,0,86400) and number(track["end"],0,86400) and track["end"]>track.start,"Invalid tween interval")
            assert(track.ease==nil or track.ease=="linear" or track.ease=="smooth","Invalid tween easing")
        end
        for _,k in ipairs({"blink","mouth"}) do
            local actor = node[k]
            if actor then
                assert(type(actor.item)=="string" and keys["pose:"..actor.item] and number(actor.period,.001,86400)
                       and number(actor.variant,0,65535) and math.floor(actor.variant)==actor.variant,"Invalid actor cycle")
                if k=="blink" then assert(number(actor.closedFor,0,actor.period),"Invalid blink duration") end
            end
        end
        local audio = {}
        for _,cue in ipairs(node.audio or {}) do
            assert(type(cue.entity)=="string" and not audio[cue.entity] and number(cue.volume,0,1)
                   and number(cue.fadeSeconds or 0,0,10),"Invalid audio cue")
            audio[cue.entity] = true
        end
        node.ends = prefixEnds(node.text)
        nodes[node.id] = node
    end
    assert(nodes[story.start],"Missing start node")
    for _,node in ipairs(story.nodes) do
        validateValues(node.set)
        assert(not node.next or nodes[node.next],"Unknown next story node")
        local count = #(node.choices or {})
        assert(count <= 4,"At most four choices fit the story UI")
        choiceSlots = math.max(choiceSlots, count)
        for _,choice in ipairs(node.choices or {}) do
            assert(type(choice.text)=="string" and nodes[choice.next],"Invalid branch target")
            validateValues(choice.when)
            validateValues(choice.set)
        end
    end
    if story.choiceSlots then
        assert(number(story.choiceSlots,choiceSlots,4) and math.floor(story.choiceSlots)==story.choiceSlots,"Invalid choiceSlots")
        choiceSlots = story.choiceSlots
    end
end

-- A deterministic inspection point. Runtime rendering and inspection use the same sampler.
function preview_node(id, seconds)
    assert(nodes[id] and number(seconds,0,86400),"Invalid story preview sample")
    for _,record in pairs(audioSources) do record.handle:audio_stop() end
    audioSources, variables = {}, {}
    setValues(story.variables)
    setValues(nodes[id].set)
    previous, current, elapsed, revealed, automatic, frozen = nil,nodes[id],seconds,false,false,true
    status = ""
    display()
end

function init()
    story = datasets.story
    validate()
    variables, elapsed, revealed, automatic = {}, 0, false, false
    setValues(story.variables)
    current = nodes[story.start]
    setValues(current.set)
    -- GameUi becomes available on the first update after initialization commits.
end

function update(dt)
    if not started then
        started = true
        if story.preview then preview_node(story.preview.node,story.preview.seconds or 0)
        else sound(current); display() end
    end
    if frozen then return end
    elapsed = math.min(86400,elapsed+math.max(0,dt))
    for id,record in pairs(audioSources) do
        if record.stop then
            record.stop = record.stop-dt
            if record.stop <= 0 then record.handle:audio_stop(); audioSources[id]=nil end
        end
    end
    if self:pressed("vn-load") then restore()
    elseif self:pressed("vn-save") then writeSlot()
    elseif self:pressed("vn-auto") then automatic = not automatic
    else
        for i,choice in ipairs(choices) do
            if self:pressed("vn-choice-" .. i) then
                setValues(choice.set)
                enter(choice.next,false)
                return
            end
        end
        local manual = self:pressed("vn-next")
        local finished = textCount(current, elapsed, revealed) == #current.ends
        if manual and not finished then revealed = true
        elseif manual or (automatic and finished and elapsed >= current.duration) then
            local waiting = false
            for _,choice in ipairs(current.choices or {}) do if available(choice) then waiting = true end end
            if not waiting then
                if current.next then enter(current.next,false); return
                elseif manual then enter(story.start,true); return
                else automatic = false end
            end
        end
    end
    display()
end

function shutdown()
    for _,record in pairs(audioSources) do record.handle:audio_stop() end
end

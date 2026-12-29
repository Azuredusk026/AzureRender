-- One instance per azure.script entity. Game data enters through a v2 .azlualibs table.
local story, nodes, variables, variableNames, slot, choiceSlots
local saveSlots, activeSlot, globalSlot, global, known
local current, elapsed, revealed, automatic, previous, originTime, originRevealed
local timeError = 0
local shown, choices, lastCommands, audioSources, started = {}, {}, nil, {}, false
local status, frozen = "", false
local document
local backlog, backlogCursor, hidden, skipRead, forceFast, skipCurrent = {}, 0, false, false, false, false
local pendingSaveSlot
local typography, reader, journal, choicesComplete, finishedAt, lineRead, choiceLine
local checkpoint, persist, restorePoint, bindReader
if editor_watch then editor_watch.story = {} end

local function number(v, low, high)
    return type(v) == "number" and v >= low and v <= high
end

local function scalar(value)
    return type(value) == "boolean" or number(value, -9007199254740991, 9007199254740991)
        or (type(value) == "string" and #value <= 4096 and not value:find("\0", 1, true))
end

local function copy(row)
    local out = {}
    for i, value in ipairs(row) do out[i] = value end
    return out
end

-- Expansion adds derived fields only to the document and its node records.
-- Keep the declared tables intact for libraries that also consume the dataset.
local function record(source)
    local out = {}
    for k, value in pairs(source) do out[k] = value end
    return out
end

local function indexed(name)
    return name == "pose" or name == "motion" or name == "deform" or name == "particle"
        or name == "light" or name == "lightColor"
end

local function identity(row)
    if indexed(row[1]) then return row[1] .. ":" .. tostring(row[2]) end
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

local function slotKey(index)
    if index == 1 then return slot end
    return slot .. "-" .. tostring(index)
end

local function now()
    if self.time then
        local ok, value = pcall(function() return self:time() end)
        if ok and number(value, 0, 2147483647) then return value end
    end
    return elapsed
end

local function valueMatches(actual, condition)
    if type(condition) ~= "table" then return actual == condition end
    local op, expected = condition.op or "==", condition.value
    if expected == nil then return false end
    if op == "==" then return actual == expected end
    if op == "!=" then return actual ~= expected end
    if type(actual) ~= "number" or type(expected) ~= "number" then return false end
    if op == ">=" then return actual >= expected end
    if op == ">" then return actual > expected end
    if op == "<=" then return actual <= expected end
    if op == "<" then return actual < expected end
    return false
end

local function applyValue(currentValue, value)
    if type(value) ~= "table" then return value end
    local op, amount = value.op, value.value
    if (op == "+=" or op == "-=" or op == "+" or op == "-") and type(currentValue) == "number" and type(amount) == "number" then
        local result = currentValue + ((op == "+=" or op == "+") and amount or -amount)
        assert(number(result, -9007199254740991, 9007199254740991), "Story arithmetic out of range")
        return result
    end
    return currentValue
end

local function globalWrite()
    if not story or story.storyVersion ~= 2 then return true end
    if not global or not self:try_write_save(globalSlot, global) then
        status = "Global progress unavailable"
        return false
    end
    return true
end

local function globalRead(nodeId)
    return global and known[global[4]][nodeId] == true
end

-- Keep the original dense fields readable and continue long read lists in
-- bounded blocks. The membership index is runtime-only and independent of
-- chapter order. The binding caps each nested array at 1,024 entries.
local function addGlobal(bucket, value)
    if type(value)~="string" or #value>256 or known[bucket][value] then return end
    if bucket==global[4] and not nodes[value] then return end
    local list=bucket
    if #bucket>=512 then
        if bucket~=global[4] then return end
        global[8]=global[8] or {}
        local pages=global[8]
        if #pages==0 or #pages[#pages]>=512 then pages[#pages+1]={} end
        list=pages[#pages]
    end
    list[#list+1]=value
    known[bucket][value]=true
end

local function markRead(node)
    if not global or not node then return end
    addGlobal(global[4], node.id)
    for _, entry in ipairs(story.gallery or {}) do
        if entry.unlock == node.id then
            local bucket = entry.type == "bgm" and global[6] or global[5]
            addGlobal(bucket, entry.id)
        end
    end
    globalWrite()
    if self.ui_text then self:ui_text("vn-gallery-count", tostring(#(story.gallery or {}))) end
end

local function addBacklog(node)
    if not node or node.text == "" then return end
    local voice = nil
    if node.audio and node.audio[1] then voice = node.audio[1].entity end
    backlog[#backlog + 1] = {speaker=node.speaker, text=node.text, voice=voice}
    if #backlog > (story.backlogLimit or 128) then table.remove(backlog, 1) end
    backlogCursor = #backlog
    if self.ui_text then
        self:ui_text("vn-backlog-count", tostring(#backlog))
        self:ui_text("vn-backlog", node.speaker .. "\n" .. node.text)
    end
end

local function interpolate(a, b, f)
    if f <= 0 then return copy(a) end
    if f >= 1 then return copy(b) end
    local row = copy(b)
    if b[1] == "lensWeatherFirst" then return copy(a) end
    local first = indexed(b[1]) and 3 or 2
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

-- Legacy plain text uses the UTF-8 lead-byte count. Keep only the last
-- visible prefix, instead of allocating one offset per glyph in the book.
local function glyphCount(text)
    local _,count=text:gsub("[^\128-\191]","")
    return count
end

local prefixLine, prefixSize, prefixValue
local function prefix(node,count)
    if count==0 then return "" end
    if count>=node.glyphs then return node.text end
    if prefixLine==node and prefixSize==count then return prefixValue end
    local bytes=count
    if node.glyphs~=#node.text then
        local low,high=count+1,math.min(#node.text,4*count+1)
        while low<high do
            local split=math.floor((low+high)/2)
            if glyphCount(node.text:sub(1,split))>count then high=split else low=split+1 end
        end
        bytes=low-1
    end
    prefixLine,prefixSize,prefixValue=node,count,node.text:sub(1,bytes)
    return prefixValue
end

local function totalText(node)
    return node.glyphs or 0
end
local function textCount(node, seconds, full)
    local speed = reader and reader.config.speed or story.charactersPerSecond or 32
    if typography and node==current and seconds==elapsed then
        typography.bind(current,variables)
        return typography.reveal(seconds,full and 0 or speed)
    end
    if full then return totalText(node) end
    return math.min(totalText(node), math.floor(seconds * speed))
end

local function localized(key,fallback)
    return typography and typography.label(key,fallback) or fallback
end

-- nil selects a legacy unvoiced cycle. A zero level is measured silence,
-- including a delayed voice, an outgoing plate and a silent editor seek.
local function voiceLevel(node)
    if not node.voiced then return nil end
    local rms = 0
    for _, record in pairs(audioSources) do
        if record.node==node and record.cue.channel=="voice" and not record.stop and record.handle:audio_playing() then
            rms=math.max(rms,record.handle:audio_envelope())
        end
    end
    return rms
end

-- Each time sample starts from its authored preset. Frame rate and seek history
-- cannot accumulate drift in sprite poses, camera position, or color grading.
local function sample(node, seconds, full)
    local rows, indices = {{"reset"}}, {}
    for _, row in ipairs(node.visual) do
        rows[#rows+1] = copy(row)
        indices[identity(row)] = #rows
    end
    for _, track in ipairs(node.tracks or {}) do
        if seconds >= track.start then
            local fraction = (seconds - track.start) / (track["end"] - track.start)
            if track.ease == "smooth" then fraction = smooth(fraction) end
            rows[indices[identity(track.to)]] = interpolate(track.from, track.to, fraction)
        end
    end
    local speaking = not full and textCount(node,seconds,false) < totalText(node)
    local rms = voiceLevel(node)
    if document then document.face(node, rows, indices, seconds, speaking, rms) end
    local mouth = node.mouth
    if mouth and ((rms and rms>=.018) or (not rms and speaking and seconds % mouth.period >= mouth.period * .5)) then
        rows[indices["pose:" .. mouth.item]][7] = mouth.variant
    end
    local blink = node.blink
    if blink and seconds % blink.period >= blink.period - blink.closedFor then
        rows[indices["pose:" .. blink.item]][7] = blink.variant
    end
    if document then document.sampleTimeline(story, node, rows, indices, seconds) end
    return rows
end

local function effect(key, value)
    if shown[key] == value then return end
    shown[key] = value
    if type(value) == "boolean" then self:ui_visible(key, value) else self:ui_text(key, value) end
end

local function available(choice)
    for k, value in pairs(choice.when or {}) do if not valueMatches(variables[k], value) then return false end end
    return true
end

local function activeRegion(hotspot)
    return not hidden and (not reader or reader.page == "play") and (not hotspot.source or hotspot.source == current.id) and available(hotspot)
end

-- Compose either a live line or an isolated gallery frame. Only live
-- playback exposes exploration regions to the input router.
local function compose(node,seconds,full,prior,priorTime,priorRevealed,interactive)
    local rows = sample(node, seconds, full)
    local fx = node.transitionEffect
    local length = fx and (fx.duration or node.transition or 0) or 0
    local progress = length > 0 and math.min(1, math.max(0, (seconds - (fx.start or 0)) / length)) or 1
    local origin
    if prior and (seconds < (node.transition or 0) or progress < 1) then
        origin = sample(prior, priorTime, priorRevealed)
    end
    if prior and seconds < (node.transition or 0) then
        local before = {}
        for _, row in ipairs(origin) do before[identity(row)] = row end
        local ratio = smooth(seconds / node.transition)
        for i = 2, #rows do
            local start = before[identity(rows[i])]
            if start then rows[i] = interpolate(start, rows[i], ratio) end
        end
    end
    -- Node time is independent of the outgoing transition and freezes on preview.
    if story.castFrame then rows[#rows+1] = story.castFrame end
    if document then rows[#rows+1] = {"time", seconds} end
    if interactive then
        local regions = {"regions"}
        for _, hotspot in ipairs(story.hotspots or {}) do
            if activeRegion(hotspot) then
                local r = hotspot.rect
                regions[#regions+1] = {hotspot.id, localized("hotspot/"..hotspot.id,hotspot.label or hotspot.id), r[1], r[2], r[3], r[4], hotspot.layer or ""}
            end
        end
        if #regions > 1 then rows[#rows+1] = regions end
    end
    -- Freeze the actual branch origin, including its pose, light and clock.
    -- The engine validates both plates in one ui_layers transaction.
    if origin and progress < 1 then
        if story.castFrame then origin[#origin+1] = story.castFrame end
        origin[#origin+1] = {"time", priorTime}
        rows[#rows+1] = {"transition", fx.kind, progress, fx.amount or 1, fx.softness or .06, fx.rule or "", origin}
    end
    return rows,progress
end

-- Variable writes enter a node, restore a point or seek the editor. Each
-- invalidates the row mapping, even on a loop back to the same node.
local function syncChoices(complete)
    if reader and choiceLine==current and choicesComplete==complete then return end
    local indices = {}
    choices = {}
    if complete then
        for index,choice in ipairs(current.choices or {}) do
            if available(choice) then
                choices[#choices+1] = choice
                indices[#choices] = index
            end
        end
    end
    if not reader then return end
    self:ui_repeat(story.uiTargets.choices,#choices)
    for visible,choice in ipairs(choices) do
        local caption=typography and typography.choice(current,choice,indices[visible],variables) or choice.text
        self:ui_text("vn-option-"..visible,caption)
    end
    choiceLine,choicesComplete=current,complete
end

local function display()
    if editor_watch then
        local playhead = editor_watch.story
        playhead.node, playhead.seconds, playhead.frozen = current.id, elapsed, frozen
        editor_watch.variables = variables
    end
    local rows,progress=compose(current,elapsed,revealed or skipCurrent or forceFast,
                                previous,originTime,originRevealed,true)
    if not same(lastCommands, rows) then self:ui_layers(rows); lastCommands = rows end
    local count = textCount(current, elapsed, revealed or skipCurrent or forceFast)
    if document then document.style(story, current, shown) end
    if reader then reader.typewriter(current,count,elapsed,revealed or skipCurrent or forceFast or frozen) end
    effect("vn-speaker", typography and typography.speaker(current) or current.speaker)
    if not typography then effect("vn-text", prefix(current,count)) end
    if current.transitionEffect then
        effect("vn-transition", current.transitionEffect.kind or "dissolve")
        effect("vn-transition-progress", tostring(previous and progress or 1))
    else
        effect("vn-transition", "")
        effect("vn-transition-progress", "0")
    end
    if shown.auto ~= automatic then
        shown.auto = automatic
        self:ui_class("vn-auto", "active", automatic)
    end
    local complete = count == totalText(current)
    if complete then
        if not finishedAt then finishedAt = elapsed end
        if reader and not lineRead and not frozen and reader.page == "play" then
            -- Completion survives rollback, load and changes of speed or
            -- language. Global read history cannot describe this visit.
            lineRead, revealed = true, true
            if not globalRead(current.id) then markRead(current) end
        end
    end
    syncChoices(complete)
    local feedback = status
    if feedback == "" and complete and #choices == 0 and not current.next and not current.link then
        feedback = localized("message/ending",(story.messages or {}).ending or "End. Continue to restart.")
    end
    effect("vn-status", feedback)
    if reader then
        self:ui_visible(story.uiTargets.choices, #choices>0 and not hidden and reader.page=="play")
        return
    end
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
    return localized("message/"..key,(story.messages or {})[key] or fallback)
end

local function setValues(update)
    for k,v in pairs(update or {}) do variables[k] = applyValue(variables[k], v) end
end

local nextCue
local function gain(cue)
    return cue.volume * (reader and reader.config[cue.channel or "se"] / 10 or 1)
end

local function stopAll()
    for _,record in pairs(audioSources) do record.handle:audio_stop() end
    audioSources, nextCue = {}, nil
end

-- An audio key takes ownership until the next key for that entity or
-- its explicit end. An expired replacement must not reveal an older key.
local function cuesAt(cues,seconds)
    local wanted, boundary = {}, nil
    local t=seconds+1e-9
    for _,cue in ipairs(cues or {}) do
        local start=cue.start or 0
        if start>t then boundary=start;break end
        wanted[cue.entity]=cue
    end
    for id,cue in pairs(wanted) do
        if cue.duration then
            local finish=(cue.start or 0)+cue.duration
            if t>=finish then wanted[id]=nil
            elseif not boundary or finish<boundary then boundary=finish end
        end
    end
    return wanted,boundary
end

local function playAt(source,seconds,absolute)
    if not seconds or (seconds==0 and not absolute) then return source:try_audio_play() end
    local base=source:get("azure.audio-source","startOffsetSeconds")
    source:set("azure.audio-source","startOffsetSeconds",absolute and seconds or base+seconds)
    local ok=source:try_audio_play()
    source:set("azure.audio-source","startOffsetSeconds",base)
    return ok
end

local function sound(node,at)
    local seconds=at or elapsed
    local wanted
    wanted,nextCue=cuesAt(node.audio,seconds)
    for id, record in pairs(audioSources) do
        if not wanted[id] and record.stop == nil then
            if record.cue.duration and (record.node==node or record.cue.channel=="voice") then
                record.handle:audio_stop()
                audioSources[id]=nil
            else
                record.handle:set("azure.audio-source", "gainFadeMs", math.floor(record.fade*1000+.5))
                record.handle:set("azure.audio-source", "volume", 0)
                record.stop = record.fade
            end
        end
    end
    for _, cue in pairs(wanted) do
        local record = audioSources[cue.entity]
        if not record or record.cue ~= cue or record.stop then
            local source = record and record.handle or self:find(cue.entity)
            if source and source:has("azure.audio-source") then
                local fade = cue.fadeSeconds or 0
                local retrigger=record and (cue.duration or record.cue.duration or cue.channel=="voice")
                if retrigger then source:audio_stop() end
                if (not record or retrigger) and fade>0 then source:set("azure.audio-source","volume",0) end
                local seek=cue.duration and cue.channel=="voice" and math.max(0,seconds-(cue.start or 0))
                if not source:audio_playing() and not playAt(source,seek) then
                    status = message("audioUnavailable","Audio unavailable")
                end
                source:set("azure.audio-source","gainFadeMs",math.floor(fade*1000+.5))
                source:set("azure.audio-source","volume",gain(cue))
                audioSources[cue.entity] = {handle=source, fade=fade, cue=cue, node=node}
            else status = message("audioUnavailable","Audio unavailable") end
        end
    end
end

local function releaseFades(dt)
    for id,record in pairs(audioSources) do
        if record.stop then
            record.stop = record.stop-dt
            if record.stop <= 0 then record.handle:audio_stop(); audioSources[id]=nil end
        end
    end
end

local function enter(id, restart)
    previous, originTime, originRevealed = current, elapsed, revealed
    if restart then
        previous, variables, automatic = nil, {}, false
        setValues(story.variables)
    end
    current, elapsed, revealed, status = nodes[id], 0, false, ""
    finishedAt, lineRead, choiceLine = nil,false,nil
    skipCurrent = skipRead and ((reader and reader.config.skip==2) or globalRead(id))
    timeError = 0
    setValues(current.set)
    if typography then typography.invalidate() end
    if journal then
        local point = checkpoint()
        journal.visit(point,restart)
        if not persist(slot.."-auto","",point) then status=typography and typography.phrase("autosaveFailed","自动保存失败") or "自动保存失败" end
        if started then sound(current) end
        display()
        if current.movie then reader.video(current.movie) end
        return
    end
    addBacklog(current)
    markRead(current)
    local values = {}
    for i,k in ipairs(variableNames or {}) do values[i] = {k, variables[k]} end
    local snapshot = {1, story.id, story.revision, current.id, elapsed, revealed, automatic, values,
                      previous and previous.id or "", originTime or 0, originRevealed or false}
    if story.storyVersion == 2 and self:try_write_save(slot .. "-auto", snapshot) then end
    if started then sound(current) end
    display()
end

local function follow(target)
    if target.link then
        local candidate = {}
        for k,v in pairs(variables) do candidate[k] = v end
        -- Node entry already applied the node's updates. A linked choice
        -- applies its own arithmetic to a copy, so a failed handoff can retry.
        if target ~= current then
            for k,v in pairs(target.set or {}) do candidate[k] = applyValue(candidate[k], v) end
        end
        automatic = false
        if not document.leave(story, target.link, candidate) then
            status = message("linkFailed","Link failed")
            display()
        end
        return
    end
    if journal then journal.update(checkpoint()) end
    if target ~= current then setValues(target.set) end
    enter(target.next, false)
end

checkpoint = function()
    return journal.point(current,elapsed,revealed or skipCurrent or forceFast,automatic,variables,
                         previous,originTime,originRevealed)
end

persist = function(key,preview,point,ticket)
    if typography then typography.bind(current,variables) end
    return journal.save(key,point or checkpoint(),preview,typography and typography.plain() or current.text,ticket)
end

restorePoint = function(point,patch)
    stopAll()
    current, elapsed, revealed, automatic, variables = nodes[point[4]],point[5],point[6],point[7],patch
    previous,originTime,originRevealed = nodes[point[9]],point[10],point[11]
    timeError, skipCurrent, skipRead, forceFast, hidden = 0,false,false,false,false
    status, finishedAt, lineRead, choiceLine, lastCommands = "",nil,false,nil,nil
    sound(current)
    if not persist(slot.."-auto","",point) then status=typography and typography.phrase("autosaveFailed","自动保存失败") or "自动保存失败" end
end

bindReader = function()
    assert(Reader and Journal, "Player screens require journal.lua and reader.lua")
    journal = Journal.open(story,nodes,variableNames)
    if story.player.richText or story.localization then
        assert(StoryText,"Formatted text requires localization.lua")
        typography=StoryText.open(story,slot,variableNames)
        typography.apply()
    end
    return Reader.open(story,nodes,slot,journal,{
        slot=slotKey,
        cuesAt=cuesAt,
        playAt=playAt,
        save=persist,
        restore=restorePoint,
        redraw=display,
        text=typography,
        translated=function()
            choiceLine,finishedAt,status=nil,nil,""
        end,
        transcript=function(line,point)
            return typography and typography.transcript(line,point,variables) or line.text
        end,
        status=function(value) status=value;effect("vn-status",value) end,
        unlocked=function(entry)
            local bucket=entry.type=="bgm" and global[6] or global[5]
            return known[bucket][entry.id]==true
        end,
        interrupted=function(entity)
            local record=audioSources[entity]
            if record and record.paused and not record.interrupted then
                record.interrupted=record.handle:audio_position()
            end
        end,
        pause=function(paused)
            for _,record in pairs(audioSources) do
                if not paused and record.interrupted then
                    local h = record.handle
                    h:set("azure.audio-source","volume",gain(record.cue))
                    playAt(h,record.interrupted,true)
                    record.paused,record.interrupted=false,nil
                elseif record.handle:audio_playing() or record.paused then
                    record.handle:audio_pause(paused)
                    record.paused=paused
                end
            end
        end,
        mix=function()
            for _,record in pairs(audioSources) do
                if not record.stop then record.handle:set("azure.audio-source","volume",gain(record.cue)) end
            end
        end,
        title=function()
            if reader.page=="play" then persist(slot.."-auto","") end
            stopAll()
            hidden,automatic,forceFast,skipRead,skipCurrent=false,false,false,false,false
            self:ui_layers({{"reset"},{"time",0}})
            lastCommands,choiceLine=nil,nil
        end,
        start=function()
            stopAll()
            skipRead, forceFast, hidden = false, false, false
            enter(story.start,true)
        end,
        stopSceneAudio=stopAll,
        galleryValues=function(node,base)
            if not node.set then return base or story.variables end
            local values={}
            for k,v in pairs(base or story.variables) do values[k]=v end
            for k,v in pairs(node.set) do values[k]=applyValue(values[k],v) end
            return values
        end,
        scene=function(play,dt,entering)
            if not play then
                stopAll()
                self:ui_layers({{"reset"},{"time",0}})
                return
            end
            local node,t=play.node,play.seconds
            if entering then
                self:ui_text("vn-scene-title",typography and typography.chapter(node) or node.chapter or "")
                local speaker=typography and typography.speaker(node) or node.speaker
                local line=typography and typography.transcript(node,nil,play.values[play.index]) or node.text
                self:ui_text("vn-scene-line",speaker.."   "..line)
            end
            if entering or (nextCue and t+1e-9>=nextCue) then sound(node,t) end
            releaseFades(dt)
            local rows=compose(node,t,true,play.prior,play.priorTime,true,false)
            self:ui_layers(rows)
        end
    })
end

local function snapshotState()
    local values = {}
    for i,k in ipairs(variableNames) do values[i] = {k, variables[k]} end
    local state = {1,story.id,story.revision,current.id,elapsed,revealed,automatic,values,
                   previous and previous.id or "",originTime or 0,originRevealed or false}
    -- Keep the save payload a dense Lua array so the Player serializer remains portable.
    state[12], state[13], state[14], state[15] = now(), current.chapter or "", current.text, lastCommands or {}
    return state
end

local function writeSlot(index, confirmed)
    index = index or activeSlot or 1
    if index < 1 or index > saveSlots then status = message("saveFailed", "Invalid save slot"); return end
    local key = slotKey(index)
    if not confirmed and self:read_save(key) ~= nil and index ~= 1 then
        pendingSaveSlot = index
        status = message("saveConfirm", "Confirm overwrite")
        return
    end
    activeSlot = index
    local state = snapshotState()
    if self:try_write_save(key,state) then status = message("saved","Saved")
    else status = message("saveFailed","Save failed") end
end

local function restore(index)
    index = index or activeSlot or 1
    local state = self:read_save(slotKey(index))
    if state == nil and index == 1 then state = self:read_save(slot) end
    if type(state) ~= "table" or (#state ~= 11 and #state ~= 15) or state[1] ~= 1 or state[2] ~= story.id or state[3] ~= story.revision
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
        if type(pair) ~= "table" or #pair ~= 2 or pair[1] ~= k or not scalar(pair[2])
           or type(pair[2]) ~= type(story.variables[k]) then
            status = message("loadFailed","No compatible save")
            return
        end
        patch[k] = pair[2]
    end
    current, elapsed, revealed, automatic, variables = nodes[state[4]],state[5],state[6],state[7],patch
    activeSlot = index
    skipCurrent = false
    timeError = 0
    previous, originTime, originRevealed = nodes[state[9]],state[10],state[11]
    status = message("loaded","Loaded")
    sound(current)
end

local function validateValues(values, condition)
    for key,v in pairs(values or {}) do
        local declared = (story.variables or {})[key]
        assert(declared ~= nil, "Unknown variable or wrong type: " .. key)
        if type(v) == "table" then
            local arithmetic = v.op == "+=" or v.op == "-=" or v.op == "+" or v.op == "-"
            local relation = v.op == ">=" or v.op == ">" or v.op == "<=" or v.op == "<"
            local equality = v.op == "==" or v.op == "!="
            for field in pairs(v) do
                assert(field == "op" or field == "value", "Unknown field in variable expression: " .. key)
            end
            assert(scalar(v.value) and type(v.value) == type(declared) and
                   ((condition and (equality or (relation and type(declared) == "number"))) or
                   (not condition and arithmetic and type(declared) == "number")),
                   "Invalid variable expression: " .. key)
        else
            assert(scalar(v) and type(v) == type(declared), "Unknown variable or wrong type: " .. key)
        end
    end
end

local function validate()
    assert(type(story)=="table" and type(story.id)=="string" and #story.id>0 and number(story.revision,1,2147483647)
           and math.floor(story.revision)==story.revision, "Invalid story identity")
    assert(story.storyVersion==nil or story.storyVersion==1 or story.storyVersion==2,
           "Unsupported Story Document version")
    assert(#story.nodes>0 and #story.nodes<=4096,"Invalid story node count")
    if story.storyVersion==2 then
        document = assert(Story, "Story Document v2 requires the story.lua library")
        document.prepare(story)
    else
        assert(not story.cast and not story.links and not story.skin and not story.chapters,
               "Cast, links, skins and chapters require Story Document v2")
    end
    slot = story.saveSlot or "visual-novel"
    assert(type(slot)=="string" and #slot <= 64 and slot:match("^[a-z0-9_-]+$"), "Invalid story save slot")
    saveSlots = story.saveSlots or 4
    assert(number(saveSlots, 1, 96) and math.floor(saveSlots) == saveSlots, "Invalid save slot count")
    assert(number(story.defaultSaveSlot or 1,1,saveSlots) and
           math.floor(story.defaultSaveSlot or 1)==(story.defaultSaveSlot or 1),"Invalid default slot")
    globalSlot = story.globalSlot or (slot .. "-global")
    assert(type(globalSlot)=="string" and #globalSlot <= 64 and globalSlot:match("^[a-z0-9_-]+$"), "Invalid global save slot")
    assert(number(story.charactersPerSecond or 32,.1,1000), "Invalid typewriter speed")
    variableNames, nodes, choiceSlots = {}, {}, 0
    for name,value in pairs(story.variables or {}) do
        assert(scalar(value), "Expected scalar story variable")
        if document then
            assert(type(name)=="string" and #name <= 64 and name:match("^[a-zA-Z0-9_-]+$")
                   and #variableNames < 256, "Invalid story variable name or count")
        end
        variableNames[#variableNames+1] = name
    end
    table.sort(variableNames)
    for _,node in ipairs(story.nodes) do
        assert(document or not (node.speakerActor or node.actors or node.theme or node.link or node.timeline),
               "Cast, links and themes require Story Document v2")
        assert(type(node.id)=="string" and #node.id>0 and not nodes[node.id],"Duplicate or empty story node")
        assert(type(node.speaker)=="string" and type(node.text)=="string" and number(node.duration,0,86400),"Invalid story line")
        assert(number(node.transition or 0,0,86400),"Invalid preset transition")
        if node.transitionEffect then
            assert(type(node.transitionEffect) == "table" and (node.transitionEffect.kind == "dissolve" or node.transitionEffect.kind == "wipe" or
                   node.transitionEffect.kind == "black" or node.transitionEffect.kind == "white" or node.transitionEffect.kind == "chromatic" or
                   node.transitionEffect.kind == "blur"), "Invalid transition effect")
            local fx = node.transitionEffect
            local length = fx.duration or node.transition or 0
            assert(number(length, 0, 86400) and number(fx.start or 0, 0, 86400 - length) and
                   number(fx.amount or 1, 0, 1) and number(fx.softness or .06, .001, .5) and
                   (fx.rule == nil or (type(fx.rule) == "string" and #fx.rule <= 1024)) and
                   (fx.kind ~= "wipe" or (fx.rule and #fx.rule > 0)), "Invalid transition effect")
        end
        local preset = story.presets[node.preset]
        assert(type(preset)=="table" and #preset>0 and #preset<320,"Missing or oversized visual preset")
        local keys, visual = {}, {}
        local function add(row)
            local k = identity(row)
            assert(not keys[k] and k~="time" and k~="reset" and k~="transition" and k~="frame" and k~="regions","Duplicate or reserved visual target")
            keys[k] = row
            visual[#visual+1] = row
        end
        for i,row in ipairs(preset) do
            if row[1]=="reset" then assert(i==1 and #row==1,"Misplaced reset")
            else add(row) end
        end
        if document then for _,row in ipairs(node.poses) do add(row) end end
        local cameraKeys = node.timeline and node.timeline.camera
        local extraCamera = cameraKeys and #cameraKeys > 0 and not keys.camera and 1 or 0
        assert(#visual + (document and 2 or 1) + extraCamera + (story.castFrame and 1 or 0) <= 320, "Expanded visual preset exceeds the command budget")
        node.visual = visual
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
        local audio, last = {}, -1
        node.voiced = false
        assert(#(node.audio or {}) <= 64, "Too many audio cues")
        for _,cue in ipairs(node.audio or {}) do
            local at = cue.start or 0
            assert(number(at,0,86400) and at >= last and type(cue.entity)=="string" and #cue.entity > 0
                   and (cue.channel==nil or cue.channel=="voice" or cue.channel=="bgm" or cue.channel=="se")
                   and audio[cue.entity] ~= at and number(cue.volume,0,1)
                   and number(cue.fadeSeconds or 0,0,10),"Invalid audio cue")
            assert(cue.duration==nil or number(cue.duration,.001,86400-at), "Invalid cue duration")
            if cue.channel=="voice" then node.voiced=true end
            audio[cue.entity], last = at, at
        end
        if not (story.player and (story.player.richText or story.localization)) then
            node.glyphs=glyphCount(node.text)
        end
        nodes[node.id] = node
    end
    assert(nodes[story.start],"Missing start node")
    if document then document.validateLinks(story, nodes) end
    local galleryIds = {}
    assert(#(story.gallery or {}) <= 512, "Too many gallery entries")
    for _, entry in ipairs(story.gallery or {}) do
        assert(type(entry.id)=="string" and entry.id:match("^[a-zA-Z0-9_-]+$") and not galleryIds[entry.id]
               and (entry.type=="cg" or entry.type=="bgm" or entry.type=="scene")
               and type(entry.asset)=="string" and #entry.asset>0 and (not entry.unlock or nodes[entry.unlock])
               and (not story.player or entry.type~="bgm" or (type(entry.entity)=="string" and #entry.entity>0))
               and number(entry.volume or 1,0,1),"Invalid gallery entry")
        if entry.sequence~=nil then
            local list=entry.sequence
            assert(story.player and entry.type=="scene" and entry.node==nil and
                   type(list)=="table" and #list>=1 and #list<=512,"Invalid gallery sequence")
            for i=1,#list do assert(nodes[list[i]],"Unknown node in gallery sequence") end
        elseif entry.type=="scene" then assert(nodes[entry.node],"Unknown gallery node") end
        galleryIds[entry.id]=true
    end
    local hotspotIds = {}
    assert(#(story.hotspots or {}) <= 256, "Too many exploration hotspots")
    for _, hotspot in ipairs(story.hotspots or {}) do
        local r = hotspot.rect
        assert(type(hotspot.id)=="string" and #hotspot.id <= 64 and hotspot.id:match("^[a-zA-Z0-9_-]+$")
               and not hotspotIds[hotspot.id] and type(r)=="table" and #r==4
               and number(r[1],0,100000) and number(r[2],0,100000) and number(r[3],0,100000)
               and number(r[4],0,100000) and r[3]>0 and r[4]>0 and nodes[hotspot.node]
               and (not hotspot.source or nodes[hotspot.source])
               and (not hotspot.layer or (type(hotspot.layer)=="string" and #hotspot.layer>0))
               and (not hotspot.label or (type(hotspot.label)=="string" and #hotspot.label<=256)),
               "Invalid exploration hotspot")
        hotspotIds[hotspot.id] = true
        validateValues(hotspot.when, true)
        validateValues(hotspot.set)
    end
    for _,node in ipairs(story.nodes) do
        validateValues(node.set)
        assert(not node.next or nodes[node.next],"Unknown next story node")
        local count = #(node.choices or {})
        assert(node.ending==nil or (type(node.ending)=="boolean" and
               (not node.ending or (not node.next and not node.link and count==0))), "Invalid ending")
        assert(count <= 512,"Choice list exceeds the UI row budget")
        choiceSlots = math.max(choiceSlots, count)
        local choiceIds={}
        for index,choice in ipairs(node.choices or {}) do
            local id=choice.id or tostring(index)
            assert(type(id)=="string" and id:match("^[%w_-]+$") and not choiceIds[id],"Invalid choice ID")
            choiceIds[id]=true
            assert(type(choice.text)=="string" and (not choice.link or document)
                   and (nodes[choice.next] or (document and choice.link)),
                   "Invalid branch target")
            validateValues(choice.when, true)
            validateValues(choice.set)
        end
    end
    if story.choiceSlots then
        assert(number(story.choiceSlots,choiceSlots,512) and math.floor(story.choiceSlots)==story.choiceSlots,"Invalid choiceSlots")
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
    choiceLine,finishedAt,lineRead=nil,nil,false
    previous, current, elapsed, revealed, automatic, frozen = nil,nodes[id],seconds,false,false,true
    timeError = 0
    status = ""
    display()
end

function init()
    story = record(datasets.story)
    story.nodes = {}
    for i, node in ipairs(datasets.story.nodes) do story.nodes[i] = record(node) end
    validate()
    variables, elapsed, revealed, automatic = {}, 0, false, false
    saveSlots, activeSlot = story.saveSlots or 4, story.defaultSaveSlot or 1
    globalSlot = story.globalSlot or (slot .. "-global")
    local storedGlobal = story.storyVersion == 2 and self:read_save(globalSlot) or nil
    global = {1, story.id, story.revision, {}, {}, {}, {}}
    known = {[global[4]]={},[global[5]]={},[global[6]]={},[global[7]]={}}
    if type(storedGlobal)=="table" and storedGlobal[1]==1 and storedGlobal[2]==story.id and storedGlobal[3]==story.revision then
        for i = 4, 7 do
            if type(storedGlobal[i])=="table" then
                for _, value in ipairs(storedGlobal[i]) do addGlobal(global[i], value) end
                -- Accept the early map-shaped draft while writing only dense arrays.
                for key, value in pairs(storedGlobal[i]) do
                    if type(key) == "string" and value == true then addGlobal(global[i], key) end
                end
            end
        end
        if type(storedGlobal[8])=="table" then
            for i,page in ipairs(storedGlobal[8]) do
                if i>7 then break end
                if type(page)=="table" then
                    for j,id in ipairs(page) do
                        if j>512 then break end
                        addGlobal(global[4],id)
                    end
                end
            end
        end
    end
    timeError = 0
    setValues(story.variables)
    current = nodes[story.start]
    if not story.player or story.preview then setValues(current.set) end
    -- GameUi becomes available on the first update after initialization commits.
end

local function legacyInput()
    if self:pressed("vn-save-confirm") and pendingSaveSlot then
        local index = pendingSaveSlot; pendingSaveSlot = nil; writeSlot(index, true)
    elseif self:pressed("vn-load") then restore()
    elseif self:pressed("vn-save") then writeSlot(1, true)
    elseif self:pressed("vn-save-1") then writeSlot(1)
    elseif self:pressed("vn-save-2") then writeSlot(2)
    elseif self:pressed("vn-save-3") then writeSlot(3)
    elseif self:pressed("vn-save-4") then writeSlot(4)
    elseif self:pressed("vn-load-1") then restore(1)
    elseif self:pressed("vn-load-2") then restore(2)
    elseif self:pressed("vn-load-3") then restore(3)
    elseif self:pressed("vn-load-4") then restore(4)
    elseif self:pressed("vn-backlog-up") then
        backlogCursor = math.max(1, backlogCursor - 1)
        local row = backlog[backlogCursor]; if row then effect("vn-backlog", row.speaker .. "\n" .. row.text) end
    elseif self:pressed("vn-backlog-down") then
        backlogCursor = math.min(#backlog, backlogCursor + 1)
        local row = backlog[backlogCursor]; if row then effect("vn-backlog", row.speaker .. "\n" .. row.text) end
    elseif self:pressed("vn-backlog-replay") then
        local row = backlog[backlogCursor]
        if row and row.voice and self.find then
            local source = self:find(row.voice)
            if source and source:has("azure.audio-source") then source:try_audio_play() end
        end
    else return false end
    return true
end

local function waitingForVoice()
    for _,cue in ipairs(current.audio or {}) do
        if cue.channel=="voice" and (cue.start or 0)>elapsed+1e-9 then return true end
    end
    for _,entry in pairs(audioSources) do
        if not entry.stop and entry.cue.channel=="voice" and entry.handle:audio_playing() then return true end
    end
    return false
end

function update(dt)
    if not started then
        started = true
        if document then document.layout(story) end
        if story.player then reader=bindReader() end
        if story.preview then
            if reader then reader.play() end
            preview_node(story.preview.node,story.preview.seconds or 0)
        else
            -- Save acknowledgements are live effects, unavailable in staged init.
            local resumed=false
            if document then
                local id, values = document.resume(story)
                if id then
                    current, variables, resumed = nodes[id], values, true
                    setValues(current.set)
                end
            end
            if reader then
                if not resumed then reader.title();return end
                reader.play()
                journal.visit(checkpoint(),true)
                persist(slot.."-auto","")
            else
                markRead(current)
                addBacklog(current)
            end
            sound(current)
            display()
        end
    end
    if frozen then return end
    if reader and reader.page=="play" and hidden then
        if self:pressed("vn-hide-ui") or self:pressed("vn-back") or self:pressed("vn-next") then
            hidden=false
            self:ui_visible("vn-unhide",false)
            self:ui_visible(story.skin.root,true)
            display()
        end
        return
    end
    if reader and reader.input(dt) then return end
    -- Carry rounding loss into the next tick so 15 steps at 60 Hz reach
    -- the same glyph, mouth and discrete track keys as a direct 0.25 s seek.
    if dt > 0 and elapsed < 86400 then
        local step = dt - timeError
        local total = elapsed + step
        timeError = (total - elapsed) - step
        elapsed = math.min(86400, total)
    end
    if nextCue and elapsed+1e-9 >= nextCue then sound(current) end
    releaseFades(dt)
    if self:pressed("vn-hide-ui") then
        hidden = not hidden
        self:ui_visible(document and story.skin.root or "dialog", not hidden)
        if reader then
            self:ui_visible("vn-unhide",hidden)
            self:ui_visible(story.uiTargets.choices,not hidden and #choices>0)
        end
    elseif self:pressed("vn-skip-read") then
        skipRead = not skipRead
        skipCurrent = skipRead and ((reader and reader.config.skip==2) or globalRead(current.id))
        status = skipRead and message("skipReadOn", "Skip Read") or message("skipReadOff", "Skip Read Off")
    elseif self:pressed("vn-fast-forward") then
        forceFast = not forceFast
        revealed = forceFast or revealed
    elseif not reader and legacyInput() then
        -- The static skin owns those actions.
    elseif self:pressed("vn-auto") then automatic = not automatic
    else
        local visible = 0
        for _, hotspot in ipairs(story.hotspots or {}) do
            local active = activeRegion(hotspot)
            if active then visible = visible + 1 end
            if active and (self:pressed("ui-region:" .. hotspot.id) or self:pressed("vn-hotspot-" .. visible)) then
                if journal then journal.update(checkpoint()) end
                setValues(hotspot.set)
                enter(hotspot.node, false)
                return
            end
        end
        if reader and not hidden and self:pressed("vn-choose") then
            local selected = choices[self:ui_row(story.uiTargets.choices)]
            if selected then follow(selected);return end
        end
        for i,choice in ipairs(choices) do
            if not hidden and self:pressed("vn-choice-" .. i) then
                follow(choice)
                return
            end
        end
        local manual = self:pressed("vn-next")
        local finished = textCount(current, elapsed, revealed or skipCurrent or forceFast) == totalText(current)
        if manual and not finished then revealed = true
        elseif manual or (reader and skipCurrent and elapsed>=.12)
            or (automatic and finished and ((reader and finishedAt and elapsed>=math.max(current.duration, finishedAt+reader.config.interval/10)
                and not waitingForVoice())
                or (not reader and elapsed>=current.duration))) then
            local waiting = false
            for _,choice in ipairs(current.choices or {}) do if available(choice) then waiting = true end end
            if not waiting then
                if current.next or current.link then follow(current); return
                elseif reader and manual then reader.title();return
                elseif manual then enter(story.start,true); return
                else automatic = false end
            end
        end
    end
    display()
end

function shutdown()
    if reader then reader.shutdown() end
    stopAll()
end

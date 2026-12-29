-- Opt-in player screens. This library owns UI navigation, not the story clock.
-- Named inputs are shared by RML, keyboard bindings and replay.
Reader = {}

local function integer(v,a,b)
    return type(v)=="number" and v>=a and v<=b and math.floor(v)==v
end

local function pressed(name) return self:pressed("vn-" .. name) end
local function text(name,value) self:ui_text("vn-" .. name, value) end
local function show(name,visible) self:ui_visible("vn-" .. name,visible) end
local function selected(name) return self:ui_row("vn-" .. name) end

local function formatStamp(t)
    if t == "" then return "—" end
    return t:sub(1,4).."/"..t:sub(5,6).."/"..t:sub(7,8).."   "..t:sub(9,10)..":"..t:sub(11,12)..":"..t:sub(13,14)
end

local function settings(story,slot,hooks,tr)
    local options = {
        {"bgm",0,10,10}, {"se",0,10,10}, {"voice",0,10,10},
        {"speed",1,120,math.max(1,math.min(120,math.floor(story.charactersPerSecond or 32)))},
        {"interval",1,100,15}, {"skip",1,2,1}, {"mode",0,1,0}, {"resolution",0,3,3}
    }
    local key = slot .. "-prefs"
    local saved = self:read_save(key)
    if type(saved) ~= "table" or saved[1] ~= 1 or saved[2] ~= story.id then saved = {} end
    local config = {}
    for i,p in ipairs(options) do
        config[p[1]] = integer(saved[i+2], p[2], p[3]) and saved[i+2] or p[4]
    end
    local function window(apply)
        local component = "azure.window-presentation"
        if not self:has(component) or editor_watch then return false end
        if apply then
            self:set(component,"mode",config.mode)
            self:set(component,"resolution",config.resolution)
            self:set(component,"pending",true)
        else
            config.mode = self:get(component,"mode")
            config.resolution = self:get(component,"resolution")
        end
        return true
    end
    local video = window(integer(saved[9],0,1) and integer(saved[10],0,3))
    local function display()
        for _,name in ipairs({"bgm","se","voice"}) do
            text(name.."-value", tostring(config[name]*10).."%")
        end
        text("speed-value", tostring(config.speed)..tr("speedUnit"," 字 / 秒"))
        text("interval-value", string.format("%.1f",config.interval/10)..tr("secondsUnit"," 秒"))
        text("skip-value", config.skip == 1 and tr("readOnly","仅读过的内容") or tr("all","全部文字"))
        text("mode-value", video and (config.mode == 1 and tr("borderless","无边框全屏") or tr("window","窗口")) or tr("host","由宿主控制"))
        local size = ({"1280 × 720","1600 × 900","1920 × 1080",tr("custom","自定义")})[config.resolution+1]
        text("resolution-value", video and (config.mode == 1 and tr("monitor","跟随显示器") or size) or tr("host","由宿主控制"))
    end
    local function input()
        for _,p in ipairs(options) do
            local name = p[1]
            local d = pressed(name.."-more") and 1 or (pressed(name.."-less") and -1 or 0)
            if d ~= 0 then
                if (name=="mode" or name=="resolution") and not video then return end
                if name=="resolution" and config.mode==1 then return end
                if name=="skip" or name=="mode" then
                    config[name] = p[2] + p[3] - config[name]
                elseif name=="resolution" then
                    config[name] = (config[name] == 3 and (d>0 and 0 or 2) or (config[name]+d)%3)
                else
                    local step = (name=="speed" and 4) or (name=="interval" and 5) or 1
                    config[name] = math.min(p[3], math.max(p[2], config[name]+d*step))
                end
                if name=="mode" or name=="resolution" then window(true) end
                local values = {1,story.id}
                for i,entry in ipairs(options) do values[i+2]=config[entry[1]] end
                text("notice", self:try_write_save(key,values) and "" or tr("tempSettings","设置暂时只在本次游戏中生效"))
                hooks.mix()
                display()
                return
            end
        end
    end
    return config, display, input
end

function Reader.open(story, nodes, slot, journal, hooks)
    local spec = story.player
    assert(story.storyVersion == 2 and type(spec)=="table" and type(spec.title)=="string"
           and #spec.title > 0 and #spec.title <= 256 and #slot <= 57 and integer(spec.pageSize or 6,1,6),
           "Invalid reader settings")
    local lang=hooks.text
    local function tr(id,fallback) return lang and lang.phrase(id,fallback) or fallback end
    local function label(id,fallback) return lang and lang.label(id,fallback) or fallback end
    local function chapter(save)
        return lang and lang.chapter(nodes[save.point[4]]) or save.chapter
    end
    local config, showSettings, editSettings = settings(story,slot,hooks,tr)
    local api = {config=config}
    local page, parent, saving, pending, capture, audition, scene
    local size = spec.pageSize or 6
    local count = story.saveSlots or 4
    local slotPage, historyPage, galleryPage = 1,1,1
    local pages, activeGallery, activeHistory, activeSlots = 1,{},{},{}
    local category = "cg"
    local quickKey, autoKey = slot.."-quick", slot.."-auto"

    local blip=spec.blip
    if blip then
        assert(type(blip.entity)=="string" and #blip.entity>0 and
            (blip.volume or .25)>=0 and (blip.volume or .25)<=1 and
            (blip.interval or .06)>=.025 and (blip.interval or .06)<=1,"Invalid typewriter sound")
    end
    local typing, glyph, nextTick, tickSource
    function api.typewriter(node,shown,seconds,skip)
        if not blip then return end
        if typing~=node or seconds==0 or shown<glyph then
            typing,glyph,nextTick=node,0,0
        end
        local changed=shown>glyph
        glyph=shown
        if skip or node.voiced or not changed or page~="play" or seconds<nextTick or config.se==0 then return end
        nextTick=seconds+(blip.interval or .06)
        tickSource=tickSource or self:find(blip.entity)
        if tickSource and tickSource:has("azure.audio-source") then
            tickSource:set("azure.audio-source","volume",(blip.volume or .25)*config.se/10)
            tickSource:try_audio_play()
        end
    end
    local take
    local function stopAudition()
        if audition then audition:audio_stop(); audition=nil end
        if take then
            for _,entry in pairs(take.playing) do entry.handle:audio_stop() end
            take=nil
        end
    end
    local function listen(entity,channel,gain,offset)
        local source = entity and self:find(entity)
        if not source or not source:has("azure.audio-source") then
            text("notice",tr("missingAudio","找不到音频"));return
        end
        hooks.interrupted(entity)
        source:audio_stop()
        source:set("azure.audio-source","gainFadeMs",0)
        source:set("azure.audio-source","volume",(gain or 1)*config[channel]/10)
        if hooks.playAt(source,offset) then text("notice",tr("playing","正在播放"));return source end
        text("notice",tr("noAudio","无法播放音频"))
    end
    -- Replay all voice events of one line, starting at its first voiced
    -- instant. The paused story retains its own transport and gain.
    local function hearLine(dt)
        take.seconds=take.seconds+dt
        if take.nextTime and take.seconds+1e-9>=take.nextTime then
            local current
            current,take.nextTime=hooks.cuesAt(take.cues,take.seconds)
            for id,entry in pairs(take.playing) do
                if entry.cue~=current[id] then entry.handle:audio_stop(); take.playing[id]=nil end
            end
            for id,cue in pairs(current) do
                if cue.channel=="voice" and not take.playing[id] then
                    local offset=cue.duration and math.max(0,take.seconds-(cue.start or 0))
                    local source=listen(id,"voice",cue.volume,offset)
                    if source then take.playing[id]={handle=source,cue=cue} end
                end
            end
        end
        if not take.nextTime then
            for _,entry in pairs(take.playing) do if entry.handle:audio_playing() then return end end
            take=nil
            text("notice","")
        end
    end
    local function switch(nextPage)
        if page ~= nextPage then stopAudition() end
        page, pending = nextPage, nil
        api.page = page
        local pane = page=="slots" or page=="settings" or page=="history" or page=="gallery"
        self:ui_visible(story.skin.root, page=="play")
        self:ui_visible(story.uiTargets.choices, page=="play")
        show("title",page=="title")
        show("panel",pane)
        for _,id in ipairs({"slots-page","settings","history","gallery","art","scene"}) do
            show(id, page==id or (page=="slots" and id=="slots-page"))
        end
        show("confirm",false)
        show("pager",pane and page~="settings")
        text("notice","")
        if page=="title" then
            local resume = journal.inspect(autoKey)
            self:ui_class("vn-continue","unavailable",not resume)
            text("continue-detail", resume and chapter(resume) or tr("noProgress","尚无进度"))
        end
        if pane then
            text("heading", ({slots=saving and tr("save","保存进度") or tr("load","读取进度"),settings=tr("settings","游戏设置"),
                              history=tr("history","对话回顾"),gallery=tr("gallery","鉴赏室")})[page])
        end
    end
    local function paginate(n, per, p)
        pages = math.max(1,math.ceil(n/per))
        local index = math.min(pages,math.max(1,p))
        text("page",string.format("%02d   /   %02d", index,pages))
        self:ui_class("vn-prev","unavailable",index==1)
        self:ui_class("vn-next-page","unavailable",index==pages)
        return index
    end
    local function slots()
        text("notice","")
        slotPage = paginate(count,size,slotPage)
        activeSlots = {}
        local offset = (slotPage-1)*size
        local visible = math.min(size,count-offset)
        self:ui_repeat("vn-slots",visible)
        for i=1,visible do
            local index = offset+i
            local key = hooks.slot(index)
            local item,occupied,ticket = journal.card(key)
            activeSlots[i] = {key=key,index=index,occupied=occupied,ticket=ticket}
            text("number-"..i,string.format("%02d",index))
            local label = item and chapter(item) or (occupied and tr("version","版本不兼容") or tr("empty","空白存档"))
            text("chapter-"..i,ticket and label or tr("protected","存档受保护"))
            text("stamp-"..i,item and formatStamp(item.stamp) or "")
            local excerpt=item and item.text or ""
            if item and lang then excerpt=hooks.transcript(nodes[item.point[4]],item.point) end
            text("excerpt-"..i,excerpt)
            local photo = item and item.image~="" and self:ui_bitmap("vn-photo-"..i,item.image)
            show("photo-"..i,not not photo)
            self:ui_class("vn-card-"..i, "empty",not item)
        end
    end
    local function history()
        historyPage=paginate(journal.count(),18,historyPage)
        activeHistory={}
        local top=journal.count()-(historyPage-1)*18
        self:ui_repeat("vn-lines",math.min(top,18))
        for i=1,math.min(top,18) do
            local index=top-i+1
            local point=journal.at(index)
            local line=nodes[point[4]]
            local voice
            for _,cue in ipairs(line.audio or {}) do
                if cue.channel=="voice" then voice=cue;break end
            end
            activeHistory[i]={index=index,voice=voice,cues=line.audio}
            text("who-"..i,lang and lang.speaker(line) or line.speaker)
            if lang then
                text("listen-"..i,tr("listen","重听"))
                text("jump-"..i,tr("jump","跳转"))
            end
            text("said-"..i,hooks.transcript(line,point))
            show("listen-"..i,voice~=nil)
        end
    end
    local function gallery()
        local matches={}
        for _,entry in ipairs(story.gallery or {}) do
            if entry.type==category then matches[#matches+1]=entry end
        end
        for _,name in ipairs({"cg","bgm","scene"}) do
            self:ui_class("vn-tab-"..name,"active",name==category)
        end
        galleryPage=paginate(#matches,6,galleryPage)
        local offset=(galleryPage-1)*6
        activeGallery={}
        self:ui_repeat("vn-shelf",math.min(#matches-offset,6))
        for i=1,math.min(#matches-offset,6) do
            local entry=matches[offset+i]
            local unlocked=not entry.unlock or hooks.unlocked(entry)
            activeGallery[i]=unlocked and entry or false
            local art=unlocked and category~="bgm" and entry.asset and self:try_ui_image("vn-cover-"..i,entry.asset)
            show("cover-"..i,not not art)
            text("album-"..i,unlocked and label("gallery/"..entry.id,entry.title or entry.id) or tr("locked","尚未解锁"))
            text("catalog-"..i,unlocked and string.format("%s    %02d",string.upper(category),offset+i) or "—")
            self:ui_class("vn-entry-"..i,"empty",not unlocked)
        end
        text("notice",#matches==0 and tr("nothing","暂无内容") or "")
        show("stop",category=="bgm")
    end
    -- A gallery follows the author's line order, never game links. One
    -- private state per visited line makes previous/next deterministic.
    local function playLine(index,continuous)
        local node=nodes[scene.order[index]]
        if not node then return end
        if not continuous then hooks.stopSceneAudio() end
        -- A forward seek is a cut at the current playhead. The outgoing
        -- plate is still required for the next line's authored transition.
        scene.prior = scene.index and index==scene.index+1 and scene.node or nil
        scene.priorTime = scene.seconds
        scene.node,scene.index,scene.seconds=node,index,0
        scene.paused,scene.ended=false,false
        scene.duration=math.max(1,node.duration)
        for _,cue in ipairs(node.audio or {}) do
            if cue.channel=="voice" and cue.duration then
                scene.duration=math.max(scene.duration,(cue.start or 0)+cue.duration)
            end
        end
        if not scene.values[index] then
            scene.values[index]=hooks.galleryValues(node,scene.values[index-1])
        end
        if scene.multi then
            text("scene-index",string.format("%02d  /  %02d",index,#scene.order))
            text("scene-pause",tr("pause","暂停"))
            self:ui_class("vn-scene-prev","unavailable",index==1)
            self:ui_class("vn-scene-next","unavailable",index==#scene.order)
        end
        hooks.scene(scene,0,true)
    end
    local function sceneInput(dt)
        if pressed("scene-restart") then playLine(1,false);return end
        if scene.multi then
            if pressed("scene-prev") then playLine(scene.index-1,false);return end
            if pressed("scene-next") or pressed("next") then playLine(scene.index+1,false);return end
            if pressed("scene-pause") then
                if scene.ended then playLine(1,false);return end
                scene.paused=not scene.paused
                hooks.pause(scene.paused)
                text("scene-pause",scene.paused and tr("resume","继续") or tr("pause","暂停"))
                return
            end
        end
        if scene.paused or scene.ended then return end
        scene.seconds=math.min(scene.duration,scene.seconds+dt)
        hooks.scene(scene,dt,false)
        if scene.seconds>=scene.duration then
            if scene.index<#scene.order then playLine(scene.index+1,true)
            else
                scene.ended=true
                if scene.multi then
                    hooks.pause(true)
                    text("scene-pause",tr("restart","重播"))
                end
            end
        end
    end
    local function resume()
        capture, scene = nil, nil
        switch("play")
        hooks.pause(false)
        hooks.redraw()
    end
    local function close()
        if pending then pending=nil; show("confirm",false); return end
        if page=="art" or page=="scene" then
            if scene and scene.multi then show("scene-controls",false) end
            scene=nil
            hooks.scene(nil)
            switch("gallery")
            gallery()
        elseif parent=="title" then switch("title")
        else resume() end
    end
    local function load(key)
        local point, values=journal.load(key)
        if not point then
            if page=="play" then hooks.status(tr("noQuick","没有可用的快速存档"))
            elseif page=="title" then text("continue-detail",tr("noResume","尚无兼容进度"))
            else text("notice",tr("invalid","存档为空或与当前剧本不兼容")) end
            return
        end
        stopAudition()
        hooks.restore(point,values)
        resume()
        hooks.status(tr("loaded","已读取"))
    end
    local function store(key,preview,ticket)
        local saved,reason=hooks.save(key,preview,nil,ticket)
        if not saved then
            if page=="play" then
                hooks.status(tr("quickFailed","快速保存失败"))
            else
                slots()
                text("notice",reason=="changed" and tr("changed","存档已变化，请重新选择") or tr("denied","保存失败，原存档已保留"))
            end
            return
        end
        if page~="play" then resume() end
        hooks.status(key==quickKey and tr("quickSaved","已快速保存") or tr("saved","已保存"))
    end
    local thumbnail=""
    local function open(nextPage)
        parent=page
        if page=="play" then hooks.pause(true) end
        switch(nextPage)
        if nextPage=="slots" then slots()
        elseif nextPage=="history" then historyPage=1; history()
        elseif nextPage=="gallery" then gallery()
        elseif nextPage=="settings" then showSettings() end
    end
    local function captured()
        local fast=capture.fast
        thumbnail=capture.wait and self:ui_preview() or ""
        if capture.wait and thumbnail=="" and capture.left>0 then capture.left=capture.left-1;return end
        capture=nil
        if fast then store(quickKey,thumbnail)
        else saving=true; open("slots") end
    end
    local movie
    local function closeMovie(failed)
        if not movie then return end
        if movie.voice then movie.voice:audio_stop() end
        self:ui_video("vn-movie","")
        show("cinema",false)
        local target=movie.previous
        movie=nil
        if target=="play" then
            resume()
            if failed then hooks.status(tr("noVideo","无法播放视频")) end
        else
            switch("title")
            if failed then text("continue-detail",tr("noVideo","无法播放视频")) end
        end
    end
    function api.video(clip)
        assert(type(clip.asset)=="string" and clip.asset:match("^[%w_-]+:/.*%.mp4$")
               and not clip.asset:find("..",1,true) and (clip.volume or 1)>=0 and (clip.volume or 1)<=1,
               "Invalid movie reference")
        movie={previous=page,clip=clip}
        if page=="play" then hooks.pause(true) end
        if not self:ui_video("vn-movie",clip.asset) then closeMovie(true);return end
        switch("cinema")
        show("cinema",true)
        show("video-skip",clip.skippable~=false)
        text("video-toggle",tr("pause","暂停"))
    end
    local function movieInput()
        local state=self:ui_video_state("vn-movie")
        if state=="failed" or state=="ended" or state=="stopped" then
            closeMovie(state~="ended")
        elseif movie.clip.skippable~=false and (pressed("video-skip") or pressed("back")) then closeMovie(false)
        elseif pressed("video-toggle") or pressed("next") then
            local paused=state~="paused"
            self:ui_video_pause("vn-movie",paused)
            if movie.voice then movie.voice:audio_pause(paused) end
            text("video-toggle",paused and tr("resume","继续") or tr("pause","暂停"))
        elseif state=="playing" and not movie.synced then
            movie.synced=true
            local cue=movie.clip
            local voice=cue.entity and self:find(cue.entity)
            if voice and voice:has("azure.audio-source") then
                voice:set("azure.audio-source","volume",(cue.volume or 1)*config.bgm/10)
                if voice:try_audio_play() then movie.voice=voice end
            end
        end
    end
    function api.title()
        hooks.title()
        text("book",label("title",spec.title))
        text("subtitle",label("subtitle",spec.subtitle or ""))
        switch("title")
    end
    function api.play() switch("play") end
    function api.shutdown()
        if movie then
            if movie.voice then movie.voice:audio_stop() end
            self:ui_video("vn-movie","")
        end
        stopAudition()
        if tickSource then tickSource:audio_stop() end
    end
    function api.input(dt)
        if movie then movieInput();return true end
        if capture then captured();return true end
        if page=="play" then
            if pressed("save") or pressed("quicksave") then
                capture={fast=pressed("quicksave"),wait=self:ui_request_preview(),left=8}
            elseif pressed("quickload") then load(quickKey)
            elseif pressed("rollback") then
                local point,values=journal.rewind(journal.count()-1)
                if point then hooks.restore(point,values); resume() else hooks.status(tr("earliest","已到最早记录")) end
            elseif pressed("history") then open("history")
            elseif pressed("home") then api.title()
            elseif pressed("load") then saving=false; open("slots")
            elseif pressed("settings") or pressed("back") then open("settings")
            else return false end
        elseif page=="title" then
            if spec.trailer and pressed("trailer") then api.video(spec.trailer)
            elseif pressed("start") then switch("play"); hooks.start()
            elseif pressed("continue") then load(autoKey)
            elseif pressed("load") then saving=false;open("slots")
            elseif pressed("gallery") then open("gallery")
            elseif pressed("settings") then open("settings")
            elseif pressed("exit") then self:request_player_exit() end
        elseif pressed("back") or pressed("cancel") then close()
        elseif pending then
            if pressed("confirm-yes") then
                local row=pending
                pending=nil;show("confirm",false)
                store(row.key,thumbnail,row.ticket)
            end
        elseif page=="settings" then
            if story.localization and (pressed("language-next") or pressed("language-prev")) then
                local saved=lang.switch(pressed("language-next") and 1 or -1)
                hooks.translated()
                text("book",label("title",spec.title))
                text("subtitle",label("subtitle",spec.subtitle or ""))
                text("heading",tr("settings","游戏设置"))
                text("notice",saved and "" or tr("tempSettings","设置暂时只在本次游戏中生效"))
                showSettings()
            else editSettings() end
        elseif page=="scene" then
            sceneInput(dt)
        elseif page=="art" then
            if pressed("close-art") then close() end
        elseif pressed("page-next") or pressed("page-prev") then
            local delta=pressed("page-next") and 1 or -1
            if page=="history" then stopAudition();historyPage=historyPage+delta;history()
            elseif page=="slots" then slotPage=slotPage+delta;slots()
            else stopAudition();galleryPage=galleryPage+delta;gallery() end
        elseif page=="slots" and pressed("slot") then
            local row=activeSlots[selected("slots")]
            if row then
                if not row.ticket then
                    slots()
                    text("notice",tr("protectedSlot","无法读取原存档，请选择其他位置"))
                elseif not saving then load(row.key)
                elseif row.occupied then
                    text("notice","")
                    pending=row;show("confirm",true)
                    text("confirm-text",(tr("confirm","覆盖第 {slot} 号存档？")):gsub("{slot}",string.format("%02d",row.index)))
                else store(row.key,thumbnail,row.ticket) end
            end
        elseif page=="history" then
            local row=activeHistory[selected("lines")]
            if row and pressed("relisten") and row.voice then
                stopAudition()
                take={cues=row.cues,seconds=row.voice.start or 0,nextTime=0,playing={}}
                hearLine(0)
            elseif row and pressed("jump") then
                local point,values=journal.rewind(row.index)
                if point then stopAudition(); hooks.restore(point,values);resume() end
            elseif take then hearLine(dt) end
        elseif page=="gallery" then
            for _,k in ipairs({"cg","bgm","scene"}) do
                if pressed("tab-"..k) then stopAudition();category=k;galleryPage=1;gallery();return true end
            end
            if pressed("stop") then stopAudition();text("notice","") end
            if pressed("entry") then
                local entry=activeGallery[selected("shelf")]
                if not entry then text("notice",tr("progress","在剧情中解锁后可浏览"))
                elseif category=="bgm" then
                    stopAudition()
                    audition=listen(entry.entity,"bgm",entry.volume or 1)
                elseif category=="scene" then
                    switch("scene")
                    scene={order=entry.sequence or {entry.node},values={},multi=entry.sequence~=nil}
                    if scene.multi then show("scene-controls",true) end
                    playLine(1,false)
                elseif self:try_ui_image("vn-full",entry.asset) then
                    switch("art");text("caption",label("gallery/"..entry.id,entry.title or entry.id))
                else text("notice",tr("noImage","图片不可用")) end
            end
        end
        return true
    end
    return api
end

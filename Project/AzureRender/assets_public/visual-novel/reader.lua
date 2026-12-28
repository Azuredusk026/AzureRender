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

local function settings(story,slot,hooks)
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
        text("speed-value", tostring(config.speed).." 字 / 秒")
        text("interval-value", string.format("%.1f 秒", config.interval/10))
        text("skip-value", config.skip == 1 and "仅读过的内容" or "全部文字")
        text("mode-value", video and (config.mode == 1 and "无边框全屏" or "窗口") or "由宿主控制")
        local size = ({"1280 × 720","1600 × 900","1920 × 1080","自定义"})[config.resolution+1]
        text("resolution-value", video and (config.mode == 1 and "跟随显示器" or size) or "由宿主控制")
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
                text("notice", self:try_write_save(key,values) and "" or "设置暂时只在本次游戏中生效")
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
    local config, showSettings, editSettings = settings(story,slot,hooks)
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
    local function stopAudition()
        if audition then audition:audio_stop(); audition=nil end
    end
    local function listen(entity,channel,gain)
        stopAudition()
        local source = entity and self:find(entity)
        if not source or not source:has("azure.audio-source") then
            text("notice","找不到音频");return
        end
        hooks.interrupted(entity)
        source:audio_stop()
        source:set("azure.audio-source","gainFadeMs",0)
        source:set("azure.audio-source","volume",(gain or 1)*config[channel]/10)
        if source:try_audio_play() then audition=source; text("notice","正在播放")
        else text("notice","无法播放音频") end
    end
    local function switch(nextPage)
        if page ~= nextPage then stopAudition() end
        page, pending = nextPage, nil
        api.page = page
        local pane = page=="slots" or page=="settings" or page=="history" or page=="gallery"
        self:ui_visible("dialog", page=="play")
        self:ui_visible("choices", page=="play")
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
            text("continue-detail", resume and resume.chapter or "尚无进度")
        end
        if pane then
            text("heading", ({slots=saving and "保存进度" or "读取进度",settings="游戏设置",
                              history="对话回顾",gallery="鉴赏室"})[page])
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
        slotPage = paginate(count,size,slotPage)
        activeSlots = {}
        local offset = (slotPage-1)*size
        local visible = math.min(size,count-offset)
        self:ui_repeat("vn-slots",visible)
        for i=1,visible do
            local index = offset+i
            local key = hooks.slot(index)
            local item = journal.inspect(key)
            local occupied = item ~= nil or self:read_save(key) ~= nil
            activeSlots[i] = {key=key,index=index,occupied=occupied}
            text("number-"..i,string.format("%02d",index))
            text("chapter-"..i,item and item.chapter or (occupied and "版本不兼容" or "空白存档"))
            text("stamp-"..i,item and formatStamp(item.stamp) or "")
            text("excerpt-"..i,item and item.text or "")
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
            activeHistory[i]={index=index,voice=voice}
            text("who-"..i,line.speaker)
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
            text("album-"..i,unlocked and (entry.title or entry.id) or "尚未解锁")
            text("catalog-"..i,unlocked and string.format("%s    %02d",string.upper(category),offset+i) or "—")
            self:ui_class("vn-entry-"..i,"empty",not unlocked)
        end
        text("notice",#matches==0 and "暂无内容" or "")
        show("stop",category=="bgm")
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
            hooks.scene(nil)
            switch("gallery")
            gallery()
        elseif parent=="title" then switch("title")
        else resume() end
    end
    local function load(key)
        local point, values=journal.load(key)
        if not point then
            if page=="play" then hooks.status("没有可用的快速存档")
            elseif page=="title" then text("continue-detail","尚无兼容进度")
            else text("notice","存档为空或与当前剧本不兼容") end
            return
        end
        stopAudition()
        hooks.restore(point,values)
        resume()
        hooks.status("已读取")
    end
    local function store(key,preview)
        if not hooks.save(key,preview) then
            if page=="play" then hooks.status("快速保存失败") else text("notice","保存失败，原存档已保留") end
            return
        end
        if page~="play" then resume() end
        hooks.status(key==quickKey and "已快速保存" or "已保存")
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
    function api.title()
        hooks.title()
        text("book",spec.title)
        text("subtitle",spec.subtitle or "")
        switch("title")
    end
    function api.play() switch("play") end
    function api.shutdown()
        stopAudition()
        if tickSource then tickSource:audio_stop() end
    end
    function api.input(dt)
        if capture then captured();return true end
        if page=="play" then
            if pressed("save") or pressed("quicksave") then
                capture={fast=pressed("quicksave"),wait=self:ui_request_preview(),left=8}
            elseif pressed("quickload") then load(quickKey)
            elseif pressed("rollback") then
                local point,values=journal.rewind(journal.count()-1)
                if point then hooks.restore(point,values); resume() else hooks.status("已到最早记录") end
            elseif pressed("history") then open("history")
            elseif pressed("home") then api.title()
            elseif pressed("load") then saving=false; open("slots")
            elseif pressed("settings") or pressed("back") then open("settings")
            else return false end
        elseif page=="title" then
            if pressed("start") then switch("play"); hooks.start()
            elseif pressed("continue") then load(autoKey)
            elseif pressed("load") then saving=false;open("slots")
            elseif pressed("gallery") then open("gallery")
            elseif pressed("settings") then open("settings")
            elseif pressed("exit") then self:request_player_exit() end
        elseif pressed("back") or pressed("cancel") then close()
        elseif pending then
            if pressed("confirm-yes") then
                local key=pending.key
                pending=nil;show("confirm",false)
                store(key,thumbnail)
            end
        elseif page=="settings" then editSettings()
        elseif page=="scene" then
            scene.seconds = math.min(scene.seconds+dt,math.max(1,scene.node.duration))
            hooks.scene(scene.node,scene.seconds)
            if pressed("scene-restart") then scene.seconds=0 end
        elseif page=="art" then
            if pressed("close-art") then close() end
        elseif pressed("page-next") or pressed("page-prev") then
            local delta=pressed("page-next") and 1 or -1
            if page=="history" then historyPage=historyPage+delta;history()
            elseif page=="slots" then slotPage=slotPage+delta;slots()
            else stopAudition();galleryPage=galleryPage+delta;gallery() end
        elseif page=="slots" and pressed("slot") then
            local row=activeSlots[selected("slots")]
            if row then
                if not saving then load(row.key)
                elseif row.occupied then
                    pending=row;show("confirm",true)
                    text("confirm-text",string.format("覆盖第 %02d 号存档？",row.index))
                else store(row.key,thumbnail) end
            end
        elseif page=="history" then
            local row=activeHistory[selected("lines")]
            if row and pressed("relisten") and row.voice then listen(row.voice.entity,"voice",row.voice.volume)
            elseif row and pressed("jump") then
                local point,values=journal.rewind(row.index)
                if point then stopAudition(); hooks.restore(point,values);resume() end
            end
        elseif page=="gallery" then
            for _,k in ipairs({"cg","bgm","scene"}) do
                if pressed("tab-"..k) then stopAudition();category=k;galleryPage=1;gallery();return true end
            end
            if pressed("stop") then stopAudition();text("notice","") end
            if pressed("entry") then
                local entry=activeGallery[selected("shelf")]
                if not entry then text("notice","在剧情中解锁后可浏览")
                elseif category=="bgm" then listen(entry.entity,"bgm",entry.volume or 1)
                elseif category=="scene" then
                    switch("scene")
                    scene={node=nodes[entry.node],seconds=0}
                    hooks.scene(scene.node,0)
                elseif self:try_ui_image("vn-full",entry.asset) then
                    switch("art");text("caption",entry.title or entry.id)
                else text("notice","图片不可用") end
            end
        end
        return true
    end
    return api
end

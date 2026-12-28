-- Chapter selection and playback share the same scene services as background dialogue.
Dialogue={}
local view,data=datasets.canvas,datasets.master
local cfg=view.novel
local session,host,owner,show,elapsed,automatic
local spoken,history={},{}
local arrival
local context={environments={}}
local prefix=cfg.stage.id.."-"
local function label(key) return Account.text(cfg.messages[key]) end
local function copyText(key)
    if key and data.text[key] then return Account.text(key) end
    return ""
end
local function caption(row)
    local text=copyText(row.text)
    if text=="" then text="♪  "..label("replay") end
    return text
end
local function title(book,preview)
    local name=copyText(book.title).."   "..copyText(book.subtitle)
    if name:find("%S") then return name end
    if preview then
        for _,row in ipairs(book.rows) do
            if row.text then return (caption(row):gsub("[\r\n]+"," ")) end
        end
    end
    return label("replay").."  "..tostring(book.episode)
end
local function condition(book)
    local item=cfg.conditionItems[book.content]
    -- An unseen meeting at entry can be the prerequisite of the reward itself.
    if item and context.timing=="GameStart" then return not Account.profile.seen(book.id) end
    if item then
        for _,skin in ipairs(data.skins) do
            if skin.key==item then return Account.gear.active(skin.slot)==item and Account.profile.seen(book.id) end
        end
    end
    return false
end
function Dialogue.init(change)
    show,automatic=change,false
    for _,e in ipairs(data.environments) do context.environments[e.key]=e end
    context.condition=condition
end
local function stage(enabled)
    self:ui_visible(cfg.stage.id,enabled)
    self:ui_visible(view.actor.trigger,not enabled)
    for _,key in ipairs(cfg.cover) do self:ui_class(key,"modal-covered",enabled) end
    if view.music then playlistSuspend(enabled) end
end
local function close(finished)
    local book,previous=session.book,owner
    host.stop()
    session,host,owner=nil,nil,nil
    stage(false)
    if previous then
        show(previous)
        if finished then self:ui_text(previous.id.."-prompt",label("complete")) end
    elseif Dialogue.onEnd then Dialogue.onEnd(book,finished) end
end
local function paint()
    local s=session.state
    elapsed=0
    if s.kind=="done" then close(true) return end
    local choose=s.kind=="choice"
    self:ui_visible(prefix.."replies",choose)
    self:ui_visible(prefix.."next",not choose)
    self:ui_visible(prefix.."replay",s.kind=="line")
    self:ui_text(prefix.."title",title(session.book,false))
    if choose then
        for n=1,cfg.choices do
            local key=prefix.."choice-"..n
            local item=s.choices[n]
            self:ui_visible(key,item~=nil)
            if item then
                self:ui_text(key,caption(item.row))
                self:ui_class(key,"used",item.used)
            end
        end
    else
        local text=s.kind=="error" and label("failure") or s.kind=="line" and caption(s.row) or "…"
        self:ui_text(prefix.."text",text)
        self:ui_reset_scroll(prefix.."text")
    end
    self:ui_class(prefix.."auto","selected",automatic)
end
local function quiet()
    if not spoken.book then return end
    Account.audio.stop("voice")
    Account.actor.express(0,0,false)
    self:ui_visible("unity-voice-line",false)
    spoken={}
end
function Dialogue.play(book,menu,reset)
    if session or not Novel.allowed(book,Account.profile,context) or not show(nil) then return false end
    quiet()
    owner=menu
    host=Novel.perform({audio=Account.audio,actor=Account.actor,gear=Account.gear,scenery=Account.scenery,
                        date=function()return self:local_datetime() end})
    stage(true)
    self:ui_text(prefix.."text","")
    if Account.actor.enter then Account.actor.enter() end
    session=Novel.start(book,Account.profile,host,reset)
    paint()
    return true
end
local function selectBook(name,match)
    local pool=cfg.signals[name] or {}
    for j=1,#pool do
        local i=((history[name] or 0)+j-1)%#pool+1
        local book=data.chapters[pool[i]]
        if (not match or match(book)) and Novel.allowed(book,Account.profile,context) then
            history[name]=i
            return book
        end
    end
end
function Dialogue.event(name,match,timing)
    context.timing=timing
    local book=selectBook(name,match)
    local ok=book and Dialogue.play(book,nil,true)
    context.timing=nil
    return ok or false
end
local function speak()
    local book=spoken.book
    for n=spoken.index+1,#book.rows do
        local row=book.rows[n]
        if row.text and (row.op=="Text" or row.op=="VoiceText" or row.op=="PomodoroVoiceText") then
            local voiced=Account.audio.say(row.text)
            spoken.index,spoken.elapsed,spoken.talk=n,0,voiced and Novel.mouth(row)
            Account.actor.express(row.face,row.scale,spoken.talk,row.speed)
            self:ui_visible("unity-voice-line",true)
            self:ui_text("unity-voice-line",caption(row))
            return true
        end
    end
    quiet()
    return false
end
function Dialogue.signal(name)
    if session then return false end
    local book=selectBook(name)
    if not book then return false end
    quiet()
    spoken={book=book,index=0}
    return speak()
end
function Dialogue.active() return session~=nil end
function Dialogue.arrive()
    local function unseen(book) return not Account.profile.seen(book.id) end
    local first=selectBook("entry",unseen)
    arrival={book=first}
    Account.actor.greet()
    Dialogue.signal(first and "firstOpen" or "open")
end
local function input(item)
    local op=item.op
    if op=="back" then close(false) return end
    if op=="auto" then
        automatic=not automatic
        self:ui_class(item.id,"selected",automatic)
        return
    end
    local s=session.state
    if op=="replay" and s.kind=="line" then
        host.line(s.row)
        elapsed=0
    elseif op=="choice" and s.kind=="choice" then
        if session.choose(item.value) then paint() end
    elseif op=="next" and s.kind~="choice" then
        host.quiet()
        session.advance()
        paint()
    end
end
function Dialogue.step(dt,clicked,escape)
    if not session then
        if spoken.book then
            spoken.elapsed=spoken.elapsed+dt
            local playing=Account.audio.playing("voice")
            if not playing and spoken.talk then
                Account.actor.express(0,0,false)
                spoken.talk=false
            end
            if (not playing and spoken.elapsed>=1.65) or spoken.elapsed>=90 then speak() end
        end
        if arrival then
            if escape then arrival=nil quiet() return true end
            if spoken.book or Account.actor.busy() then return true end
            local book=arrival.book
            arrival=nil
            if book then return Dialogue.play(book,nil,false) end
        end
        return false
    end
    if escape then close(false) return true end
    for _,item in ipairs(cfg.stage.items) do
        if clicked(item.id) then input(item) return true end
    end
    elapsed=elapsed+dt
    local state=session.state
    if state.kind=="wait" then
        session.tick(dt)
        if state~=session.state then paint() end
    elseif state.kind=="line" then
        local hasVoice=host.spoken()
        local repeatLine=state.row.op=="AddTextLoop"
        if (automatic or repeatLine) and not hasVoice and elapsed>=(repeatLine and .4 or 1.65) then
            session.advance()
            paint()
        end
    end
    return true
end

function Account.novel(menu,item)
    local p=menu.id.."-"
    local saved=Account.profile
    local page=menu.page or 1
    if item and item.op=="shelf" then menu.shelf,page=item.value,1 end
    local shelf=cfg.shelves[menu.shelf]
    local chapters=shelf.chapters
    local pages=math.ceil(#chapters/cfg.rows)
    if item and item.op=="page" then page=math.max(1,math.min(pages,page+item.value)) end
    menu.page=page
    local start=(page-1)*cfg.rows
    local prompt=""
    if item and item.op=="episode" then
        local book=data.chapters[chapters[start+item.value]]
        if not book then return end
        local allowed,reason=Novel.allowed(book,saved,context)
        if allowed then Dialogue.play(book,menu) return end
        prompt=label("locked")
        if reason=="level" then prompt=prompt.."   "..label("level").."  "..book.level
        elseif reason=="chapter" then
            for _,q in ipairs(data.chapters) do
                if q.id==book.requires then prompt=prompt.."   "..title(q,false) break end
            end
        elseif reason=="purchase" then prompt=prompt.."   "..copyText(book.subtitle) end
    end
    for i,key in ipairs(cfg.order) do self:ui_class(p.."shelf-"..i,"selected",menu.shelf==key) end
    for i=1,cfg.rows do
        local index=start+i
        local book=data.chapters[chapters[index]]
        local key=p.."episode-"..i
        self:ui_visible(key,book~=nil)
        if book then
            local enabled=Novel.allowed(book,saved,context)
            local seen=saved.seen(book.id)
            local route=saved.story("route/"..book.id)
            local status=not enabled and label("locked") or route and route~="" and label("resume")
                        or seen and label("read") or ""
            local name=string.format("%02d   ",index)..(status~="" and status.."    " or "")..title(book,enabled)
            self:ui_text(key,name)
            self:ui_class(key,"locked",not enabled)
            self:ui_class(key,"read",seen)
        end
    end
    self:ui_text(p.."prompt",prompt)
    self:ui_text(p.."page",string.format("%d  /  %d",page,pages))
    self:ui_class(p.."back","boundary",page==1)
    self:ui_class(p.."next","boundary",page==pages)
end

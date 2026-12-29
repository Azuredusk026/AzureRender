-- Chapter selection and playback share the same scene services as background dialogue.
Dialogue={}
local view,data=datasets.canvas,datasets.master
local cfg=view.novel
local session,host,owner,show,elapsed,automatic,direction,quietTime
local spoken,history={},{}
local arrival,scheduler,room,calendar,preparing
local interludes={}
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
    calendar=Account.profile.episodes and Account.profile.episodes.calendar
    for _,e in ipairs(data.environments) do context.environments[e.key]=e end
    context.condition=condition
    if cfg.directions and cfg.directions.room and Account.profile.episodes then
        room=Direction.room(self,cfg.directions.room,Account)
        room.resume()
    end
    if view.actor.voiceTiming then Account.actor.timing=Conversation.timing(view.actor.voiceTiming) end
    if Account.actor and Account.audio and Account.audio.voiceAge then
        Account.actor.voiceCue=function(rule)
            if session or spoken.book or preparing or arrival or Dialogue.disconnected()
                    or Account.audio.playing("voice") then return end
            local id=Conversation.motion(rule,Account.setting("selfTalk",true),Account.audio.voiceAge())
            if id then Dialogue.signal("motion",id) end
        end
    end
    if view.actor.conversation then
        scheduler=Conversation.open(view.actor.conversation,Account.profile)
        for _,id in ipairs(cfg.signals.interlude or {}) do interludes[#interludes+1]=data.chapters[id] end
    end
end
function Dialogue.disconnected() return room and room.disconnected() or false end
local guideState,guideAge,pose,sprite
function Dialogue.guide(showGuide,dt)
    local guide=view.guide
    if not guide then return end
    local nextState
    if showGuide and Account.actor.inviting() then
        local series=Account.profile.episodes and Account.profile.episodes.special
        nextState=series and series.active() and "special" or "normal"
    end
    if nextState~=guideState then
        guideState,guideAge=nextState,0
        self:ui_visible(guide.id,nextState~=nil)
    elseif not guideState then return
    else guideAge=guideAge+(dt or 0) end
    local style,asset=nil,guideState and guide[guideState]
    if guideState and guide.loops then
        if guideAge<guide.delay then
            local k=Account.actor.ease(guideAge/guide.delay,view.actor.defaultEase)
            style="show-"..math.floor(k*guide.fadeFrames+.5)
        else
            local plan=guide.loops[guideState]
            local t=(guideAge-guide.delay)%plan.duration
            local frame=math.min(plan.frames-1,math.floor(t*plan.rate+.00001))
            for _,key in ipairs(plan.steps) do
                if key[1]>frame then break end
                style,asset=key[2],key[3]
            end
        end
    end
    if pose~=style then
        if pose then self:ui_class(guide.id,pose,false) end
        if style then self:ui_class(guide.id,style,true) end
        pose=style
    end
    if asset and asset~=sprite then self:ui_image(guide.image,asset) end
    sprite=asset
end
local function stage(enabled,opening)
    if enabled then Dialogue.guide(false) end
    self:ui_visible(cfg.stage.id,enabled)
    self:ui_visible(view.actor.trigger,not enabled)
    for _,key in ipairs(cfg.cover) do self:ui_class(key,"modal-covered",enabled) end
    if view.music then playlistSuspend(enabled,opening) end
end
local function close(finished)
    local book,previous=session.book,owner
    host.stop()
    if finished and Account.profile.episodes and Account.refresh then Account.refresh() end
    session,host,owner,direction=nil,nil,nil,nil
    stage(false)
    if room then room.resume() end
    if finished and not previous and cfg.conditionItems[book.content] then
        for _,skin in ipairs(data.skins) do
            if skin.key==cfg.conditionItems[book.content] then Account.gear.equip(skin) break end
        end
    end
    if previous then
        show(previous)
        if finished then self:ui_text(previous.id.."-prompt",label("complete")) end
    elseif Dialogue.onEnd then Dialogue.onEnd(book,finished) end
end
local function paint()
    local s=session.state
    elapsed,quietTime=0,0
    if s.kind=="done" then close(true) return end
    if direction then direction.paint(s) end
    local choose=s.kind=="choice"
    self:ui_visible(prefix.."replies",choose and s.ready)
    self:ui_visible(prefix.."next",not choose)
    self:ui_visible(prefix.."replay",s.kind=="line")
    self:ui_text(prefix.."title",title(session.book,false))
    if choose then
        if s.loop then self:ui_text(prefix.."text",s.row and caption(s.row) or "") end
        for n=1,cfg.choices do
            local key=prefix.."choice-"..n
            local item=s.choices[n]
            self:ui_visible(key,item~=nil)
            if item then
                self:ui_text(key,caption(item.row))
                self:ui_class(key,"used",item.used)
            end
        end
    elseif not s.motion then
        local text=s.kind=="error" and label("failure") or s.kind=="line" and caption(s.row) or "…"
        self:ui_text(prefix.."text",text)
        self:ui_reset_scroll(prefix.."text")
    end
    self:ui_class(prefix.."auto","selected",automatic)
end
local function quiet()
    if not spoken.book then return end
    if Account.actor.cancelSpeech then Account.actor.cancelSpeech() end
    Account.audio.stop("voice")
    Account.actor.express(0,0,false)
    self:ui_visible("unity-voice-line",false)
    spoken={}
end
function Dialogue.play(book,menu,reset,auto,opening)
    if session or not Novel.allowed(book,Account.profile,context,menu~=nil) or not show(nil) then return false end
    quiet()
    owner,automatic=menu,auto==true
    if room then room.pause(book) end
    if cfg.directions then direction=Direction.open(self,cfg,view.actor.trigger) end
    local effects
    if cfg.screenEffects then
        effects=cfg.directions and cfg.directions.projection and Direction.media(self,cfg,Account)
                or ScenarioEffects.open(self,cfg.screenEffects)
    end
    host=Novel.perform({audio=Account.audio,actor=Account.actor,gear=Account.gear,scenery=Account.scenery,
                        effects=effects,layout=Account.actor.layout,
                        archive=owner~=nil,direction=direction,date=function()return self:local_datetime() end,
                        playlist=view.music and function(index)playlistItem({op="track",value=index}) end})
    stage(true,opening)
    self:ui_text(prefix.."text","")
    if Account.actor.enter and not preparing then Account.actor.enter() end
    if Account.gear.enter then Account.gear.enter(book) end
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
local function deliver(row)
    local voiced=Account.audio.say(row.text)
    spoken.elapsed,spoken.talk=0,voiced and Novel.mouth(row)
    Account.actor.express(row.face,row.scale,spoken.talk,row.speed,row.ease)
    local line=copyText(row.text)
    self:ui_visible("unity-voice-line",line:find("%S")~=nil)
    self:ui_text("unity-voice-line",line)
end
local function speak()
    local book=spoken.book
    for n=spoken.index+1,#book.rows do
        local row=book.rows[n]
        if row.text and (row.op=="Text" or row.op=="VoiceText" or row.op=="PomodoroVoiceText") then
            spoken.index,spoken.elapsed=n,0
            local timing=Account.actor.timing
            if timing and timing.applies(row) and not (Account.actor.away and Account.actor.away())
                    and not (Account.actor.protected and Account.actor.protected()) then
                if timing.after(row) then
                    spoken.after=row
                    deliver(row)
                else
                    self:ui_visible("unity-voice-line",false)
                    timing.start(row,function() deliver(row) end)
                end
            else deliver(row) end
            return true
        end
    end
    quiet()
    return false
end
function Dialogue.signal(name,requested)
    if session or Dialogue.disconnected() then return false end
    local id=requested or scheduler and scheduler.reaction(name,self:local_datetime())
    local candidate=id and data.chapters[id]
    local book=candidate and Novel.allowed(candidate,Account.profile,context) and candidate or selectBook(name)
    if not book then return false end
    if scheduler and name~="idle" then scheduler.restart() end
    quiet()
    spoken={book=book,index=0}
    return speak()
end
function Dialogue.active() return session~=nil end
function Dialogue.voicing() return session or spoken.book or arrival or preparing or Dialogue.disconnected() end
local function interlude(timing)
    if not scheduler or timing=="GameStart" and calendar and calendar.active() then return false end
    context.timing=timing
    local book=scheduler.interlude(interludes,function(row) return Novel.allowed(row,Account.profile,context) end)
    local ok=book and Dialogue.play(book,nil,false)
    context.timing=nil
    if ok then
        scheduler.started(book)
        local skin=cfg.conditionItems[book.content]
        if skin then Account.gear.preview(skin) end
    end
    return ok or false
end
function Dialogue.offer(enabled)
    if scheduler then scheduler.offer(enabled and Account.profile.pending() or 0) end
end
-- The purchase notice and the idle interaction use the same catalog and eligibility.
function Dialogue.sceneryOffer(key)
    local saved=Account.profile
    local sequence=saved.episodes
    if sequence then
        if sequence.special and sequence.special.active() then return end
        local rule=cfg.directions and cfg.directions.room
        if rule then
            local _,nextIndex=sequence.next()
            if nextIndex and (nextIndex==rule.warning or nextIndex==rule.lost) then return end
        end
    end
    local pool=cfg.signals.scenery
    if key and cfg.windowStories then pool=cfg.windowStories[key] end
    for _,index in ipairs(pool or {}) do
        local book=data.chapters[index]
        if not saved.seen(book.id) and (not key or book.args[1]==key)
                and Novel.allowed(book,saved,context) then return book end
    end
end
local function eventOffer(mode)
    local book=calendar and calendar.offer(mode)
    if book and Novel.allowed(book,Account.profile,context) then return book end
end
function Dialogue.nextStory()
    local invitation=eventOffer("tap")
    if invitation then return invitation end
    local sequence=Account.profile.episodes
    local book=sequence and sequence.offer()
    if book and Novel.allowed(book,Account.profile,context) then return book end
    return Dialogue.sceneryOffer()
end
function Dialogue.invitation(reaction)
    if not view.actor.phases or not view.actor.phases.invite or session or spoken.book
            or arrival or Dialogue.disconnected() then return false end
    if reaction=="tapBreak" then return eventOffer("tap")~=nil end
    return reaction=="tap" and Dialogue.nextStory()~=nil
end
function Dialogue.interact(name)
    if Dialogue.disconnected() then
        local book=name=="tap" and room.ready(true)
        return book and Dialogue.play(book,nil,false) or false
    end
    if name=="tap" or name=="tapBreak" then
        local event=eventOffer("tap")
        if event then return Dialogue.play(event,nil,false,true) end
    end
    if name=="tap" then
        local book=Dialogue.nextStory()
        if book then return Dialogue.play(book,nil,false) end
        if interlude("Break") then return true end
    end
    if name=="tapBreak" and scheduler and scheduler.reflect() and Dialogue.event("reflect",nil,"Break") then
        scheduler.accept()
        return true
    end
    Dialogue.signal(name)
    return false
end
function Dialogue.ambient(dt,phase,available)
    if scheduler and not Dialogue.disconnected() then
        scheduler.step(dt,phase,available and not spoken.book and not session and not arrival
            and not Account.actor.busy() and Account.setting("selfTalk",true),
            function() return Dialogue.signal("idle") end)
    end
end
function Dialogue.arrive()
    if Dialogue.disconnected() then return end
    local function unseen(book) return not Account.profile.seen(book.id) end
    local first=selectBook("entry",unseen)
    local id,touch=nil,true
    if scheduler then id,touch=scheduler.welcome(self:local_datetime(),first~=nil) end
    local plan=cfg.directions and cfg.directions.room
    if first and plan and plan.tutorial and plan.tutorial.chapter==first.id then
        return Dialogue.play(first,nil,false,true,plan.tutorial)
    end
    local opening=eventOffer("arrival")
    if opening then return Dialogue.play(opening,nil,false,true) end
    arrival={book=first,touch=touch}
    if touch then Account.actor.greet() end
    Dialogue.signal(first and "firstOpen" or "open",id)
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
        elapsed,quietTime=0,0
    elseif op=="choice" and s.kind=="choice" then
        if s.ready and s.choices[item.value] and not s.choices[item.value].used then
            host.quiet()
            if session.choose(item.value) then paint() end
        end
    elseif op=="approach" and s.kind=="cue"
            or op=="skip" and (s.kind=="lead" or s.kind=="wait")
            or op=="next" and s.kind~="choice" and s.kind~="cue" then
        host.quiet()
        session.advance()
        paint()
    end
end
local function scheduled()
    if not calendar or arrival or Dialogue.disconnected() then return false end
    local op,book=calendar.tick(preparing and Account.actor.staged())
    if not op then return false end
    if op=="arm" then
        if not show(nil) then calendar.disarm() return false end
        quiet()
        Dialogue.guide(false)
        Account.actor.enter()
        preparing=true
    elseif op=="cancel" or op=="play" then
        local started=book and Dialogue.play(book,nil,false,true)
        if not started and preparing then Account.actor.release() end
        preparing=false
    end
    return true
end
function Dialogue.step(dt,clicked,escape,idle)
    if not session then
        if scheduled() then return true end
        if room and idle and not escape then
            local book=room.ready(false)
            if book then return Dialogue.play(book,nil,false) end
        end
        if spoken.book then
            spoken.elapsed=spoken.elapsed+dt
            local playing=Account.audio.playing("voice")
            local timing=Account.actor.timing
            if spoken.reset then
                spoken.reset=spoken.reset-dt
                if spoken.reset<=0 then
                    Account.actor.express(0,nil,false)
                    spoken.reset=nil
                end
            end
            if not playing and spoken.after then
                local gaze=timing.gaze
                Account.actor.express(nil,0,false,gaze.duration,gaze.ease)
                timing.start(spoken.after)
                spoken.after,spoken.talk,spoken.reset=nil,false,timing.reset
            elseif not playing and spoken.talk then
                Account.actor.express(0,0,false)
                spoken.talk=false
            end
            if (not timing or not timing.active()) and ((not playing and spoken.elapsed>=1.65)
                    or spoken.elapsed>=90) then speak() end
        end
        if arrival then
            if escape then arrival=nil quiet() return true end
            if spoken.book or Account.actor.busy() then return true end
            local book,touch=arrival.book,arrival.touch
            arrival=nil
            if book then return Dialogue.play(book,nil,false,true) end
            if touch then return interlude("GameStart") end
        end
        return false
    end
    if escape then close(false) return true end
    host.step(dt)
    if session.state.kind=="cue" and clicked(view.actor.trigger) then
        input({op="approach"})
        return true
    end
    for _,item in ipairs(cfg.stage.items) do
        if clicked(item.id) then input(item) return true end
    end
    elapsed=elapsed+dt
    local state=session.state
    if state.loop then
        local before,ready=state.row,state.ready
        session.tick(dt,host.spoken())
        if before~=state.row or ready~=state.ready then paint() end
    elseif state.kind=="wait" or state.kind=="lead" then
        session.tick(dt)
        if state~=session.state then paint() end
    elseif state.kind=="line" then
        local hasVoice=host.spoken()
        quietTime=hasVoice and 0 or quietTime+dt
        local after=direction and state.row.op=="Text" and tonumber((state.row.args or {})[2])
        local nextRow=session.book.rows[state.index+1]
        local choose=nextRow and nextRow.op=="Selection"
        if not hasVoice and ((choose and direction) or
                (automatic and ((after and quietTime>=after) or (not after and elapsed>=1.65)))) then
            session.advance()
            paint()
        end
    end
    return true
end

local function statusText(why,first)
    if why=="order" then return label("locked").."   "..title(first,false) end
    if why=="period" and first then
        local function date(key) return key:sub(1,4).."/"..key:sub(5,6).."/"..key:sub(7,8) end
        return label(why).."   "..date(first.period[1]).." – "..date(first.period[2])
    end
    if why=="work" then
        local _,xp,cost=Account.profile.episodes.special.progress(first)
        return label(why)..string.format("   %d / %d",math.floor(xp),math.ceil(cost))
    end
    return label(why)
end

local function seriesList(p,start,item)
    local series=Account.profile.episodes.special
    local msg=""
    if item and item.op=="episode" then
        local group=data.episodes.series[start+item.value]
        if group then
            local ok,why,first=series.toggle(group)
            if ok then
                Account.refresh()
                Account.audio.cue(why and "special" or "cancel")
                msg=why and copyText(group.label) or label("normal")
            else msg=statusText(why,why=="period" and group or first) end
        end
    end
    local active=series.active()
    for n=1,cfg.rows do
        local key=p.."episode-"..n
        local group=data.episodes.series[start+n]
        self:ui_visible(key,group~=nil)
        if group then
            local why=series.reason(group)
            local name=copyText(group.label)
            local _,xp,cost=series.progress(group)
            local badge=why and label(why=="order" and "locked" or why) or active==group and label("active") or ""
            if not why and cost>0 then
                badge=badge..string.format("   %d / %d",math.floor(xp),math.ceil(cost))
            end
            self:ui_text(key,badge.."    "..name)
            self:ui_class(key,"locked",why~=nil and why~="read")
            self:ui_class(key,"selected",active==group)
            self:ui_class(key,"read",why=="read")
        end
    end
    self:ui_text(p.."prompt",msg)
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
    for i,key in ipairs(cfg.order) do self:ui_class(p.."shelf-"..i,"selected",menu.shelf==key) end
    self:ui_text(p.."page",string.format("%d  /  %d",page,pages))
    self:ui_class(p.."back","boundary",page==1)
    self:ui_class(p.."next","boundary",page==pages)
    if shelf.selectSeries then return seriesList(p,start,item) end
    local prompt=""
    if item and item.op=="episode" then
        local book=data.chapters[chapters[start+item.value]]
        if not book then return end
        local allowed,reason,first=Novel.allowed(book,saved,context,true)
        if allowed then Dialogue.play(book,menu) return end
        prompt=label("locked")
        if reason=="level" then prompt=prompt.."   "..label("level").."  "..book.level
        elseif reason=="order" or reason=="work" or reason=="period" or reason=="mode" then
            prompt=statusText(reason,first)
        elseif reason=="session" then
            local n=math.ceil(saved.episodes.remaining())
            prompt=label("session")..string.format("   %02d:%02d",n//60,n%60)
        elseif reason=="chapter" then
            for _,q in ipairs(data.chapters) do
                if q.id==book.requires then prompt=prompt.."   "..title(q,false) break end
            end
        elseif reason=="purchase" then prompt=prompt.."   "..copyText(book.subtitle) end
    end
    for i=1,cfg.rows do
        local index=start+i
        local book=data.chapters[chapters[index]]
        local key=p.."episode-"..i
        self:ui_visible(key,book~=nil)
        if book then
            local enabled=Novel.allowed(book,saved,context,true)
            local seen=saved.seen(book.id)
            local route=saved.story("route/"..book.id)
            local status=not enabled and label("locked") or route and route~="" and label("resume")
                        or seen and label("read") or ""
            local name=string.format("%02d   ",index)..(status~="" and status.."    " or "")..title(book,enabled)
            self:ui_text(key,name)
            self:ui_class(key,"locked",not enabled)
            self:ui_class(key,"selected",false)
            self:ui_class(key,"read",seen)
        end
    end
    self:ui_text(p.."prompt",prompt)
end

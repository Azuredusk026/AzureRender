-- Drive the mounted reader through the same named actions as a Player project.
local disk = {}
local function open(edit)
    local book = fixture()
    book.player = {title="Signal", subtitle="Station", pageSize=3}
    book.saveSlots = 9
    book.gallery[2].entity="last-train"
    book.nodes[1].audio = {{entity="test-voice", channel="voice", volume=.8}}
    if edit then edit(book) end
    local choiceBox=(book.skin.layout and book.skin.layout.targets or {}).choices or "choices"
    local cmd
    local ui = {labels={},visible={},rows={},classes={},channels={}, bitmaps={},selected={}}
    function ui:pressed(key) return cmd == key end
    function ui:ui_text(id,value)
        local i=id:match("^vn%-option%-(%d+)$")
        if i then assert(tonumber(i)<=self.rows[choiceBox], "Caption has no corresponding row") end
        self.labels[id] = value
    end
    function ui:ui_caption(id,source,fields)
        local plain=source
        for _,pair in ipairs(fields) do plain=plain:gsub("{"..pair[1].."}",tostring(pair[2])) end
        if id~="" then self.bound=plain end
        return {plain,#plain}
    end
    function ui:ui_reveal(id,seconds,speed)
        local n=speed==0 and #self.bound or math.min(#self.bound,math.floor(seconds*speed))
        self.labels[id]=self.bound:sub(1,n)
        return n
    end
    function ui:ui_video(id,path)
        self.video=path=="" and "stopped" or "playing"
        return true
    end
    function ui:ui_video_state(id) return self.video end
    function ui:ui_video_pause(id,paused) self.video=paused and "paused" or "playing" end
    ui.style={}
    function ui:ui_style_factor(id,name,value)
        self.style[id.."/"..name]=value
    end
    function ui:ui_visible(id,show) self.visible[id] = show end
    function ui:ui_class(id,name,value) self.classes[id.."/"..name] = value end
    function ui:ui_layers(value) self.layers = value end
    function ui:ui_repeat(id,n) self.rows[id] = n end
    function ui:ui_row(id) return self.selected[id] or 0 end
    function ui:ui_request_preview() return true end
    function ui:ui_preview() return "pixels@station" end
    function ui:ui_bitmap(id,data) self.bitmaps[id]=data; return true end
    function ui:try_ui_image(id,path) self.labels[id]=path; return true end
    function ui:ui_reset_scroll() end
    function ui:has() return false end
    function ui:find(name)
        local clip = self.channels[name] or {playCount=0}
        self.channels[name]=clip
        function clip:has(k) return k == "azure.audio-source" end
        function clip:set(_,k,v) self[k]=v end
        function clip:audio_playing() return self.playing end
        function clip:audio_pause(v) self.paused=v end
        function clip:try_audio_play()
            self.playing=true
            self.lastOffset=self.startOffsetSeconds or 0
            self.playCount=self.playCount+1
            return true
        end
        function clip:audio_stop() self.playing=false end
        function clip:audio_envelope() return self.level or 0 end
        function clip:audio_position() return self.position or 0 end
        function clip:get(_,k) return self[k] or 0 end
        return clip
    end
    function ui:local_datetime() return "20261229063712" end
    function ui:read_save(id) return disk[id] end
    local issued, observed = 0, {}
    function ui:read_save_guarded(id)
        if self.unreadable==id then return {"protected"} end
        issued=issued+1
        local key=tostring(issued)
        observed[key]={slot=id, value=disk[id]}
        return {disk[id]~=nil and "ready" or "empty",key,disk[id]}
    end
    function ui:commit_save(id,key,value)
        local stamp=observed[key]
        observed[key]=nil
        if not stamp or stamp.slot~=id or stamp.value~=disk[id] then return "changed" end
        if self.denied or self.unreadable==id then return "denied" end
        disk[id]=value
        return "saved"
    end
    function ui:try_write_save(id,value)
        if self.denied then return false end
        disk[id]=value
        return true
    end
    local env = {self=ui,math=math,string=string,table=table,assert=assert,error=error,pairs=pairs,ipairs=ipairs,
        next=next,select=select,tonumber=tonumber,tostring=tostring,type=type,datasets={story=book,
            translated={story=book.id,locale="it",revision=book.revision,strings={
                title="Ultimo treno",["line/pan"]="Indizi: {clues}",["line/quiet"]="Chiave {clues}",
                ["choice/pan/wait"]="Aspetta",["ui/open"]="Inizia",["phrase/settings"]="Lingua"}}},editor_watch={}}
    for _,code in ipairs(libraries) do assert(load(code,"@reader","t",env))() end
    env.init()
    function ui:tick(key,seconds)
        cmd=key; env.update(seconds or 0); cmd=nil
    end
    ui:tick()
    ui.watch=env.editor_watch
    return ui
end

local r=open()
assert(r.visible["vn-title"] and not r.visible.dialog and not next(disk), "Title must not start a game")
r:tick("vn-start"); r:tick(nil,2.5)
assert(r.watch.story.node=="pan" and r.watch.variables.clues==0)
r:tick("vn-hide-ui")
r:tick("vn-home",5)
assert(r.visible["vn-unhide"] and not r.visible.dialog and r.watch.story.seconds==2.5)
r:tick("vn-next")
assert(not r.visible["vn-unhide"] and r.visible.dialog)
r:tick("vn-save-1")
assert(not disk["last-platform-v2"])
local plate=r.layers
r:tick("vn-hotspot-1")
assert(r.watch.story.node=="quiet" and r.watch.variables.clues==1)
r:tick("vn-rollback")
assert(r.watch.story.node=="pan" and r.watch.variables.clues==0 and r.watch.story.seconds==2.5)
local function compare(a,b)
    if type(a)~="table" then assert(a==b);return end
    assert(#a==#b);for i,v in ipairs(a) do compare(v,b[i]) end
end
compare(plate,r.layers)
r:tick("vn-hotspot-1"); r:tick(nil, 2)
r:tick("vn-quicksave"); r:tick()
local prefix="last-platform-v2"
assert(disk[prefix.."-quick"][4]=="quiet" and disk[prefix.."-quick"][15]=="pixels@station")
r:tick("vn-next");r:tick("vn-hotspot-1")
assert(r.watch.story.node=="signal" and r.watch.variables.clues==2)
r:tick("vn-quickload")
assert(r.watch.story.node=="quiet" and r.watch.variables.clues==1 and not r.watch.variables.lit)
r:tick("vn-save");r:tick();r:tick("vn-page-next")
r.selected["vn-slots"]=2
r:tick("vn-slot")
local slot=prefix.."-5"
local saved=disk[slot]
assert(saved[4]=="quiet" and saved[12]=="20261229063712" and saved[13]=="Last train")
r:tick("vn-save");r:tick()
assert(r.bitmaps["vn-photo-2"]=="pixels@station")
r:tick("vn-slot")
assert(r.visible["vn-confirm"])
r:tick("vn-cancel")
assert(saved==disk[slot] and not r.visible["vn-confirm"])
r:tick("vn-slot");r.denied=true;r:tick("vn-confirm-yes");r.denied=false
assert(saved==disk[slot], "Failed overwrite discarded the previous slot")
r:tick("vn-slot");r:tick("vn-confirm-yes")
assert(saved~=disk[slot])
-- The file behind a card can change while the page or confirmation is open.
local damaged=prefix.."-4"
r.unreadable=damaged
r:tick("vn-save");r:tick()
r.selected["vn-slots"]=1
r:tick("vn-slot")
assert(not disk[damaged] and r.visible["vn-panel"] and not r.visible["vn-confirm"],
       "Unreadable saves must not be treated as vacant slots")
assert(r.labels["vn-chapter-1"]=="存档受保护" and r.labels["vn-notice"]~="")
r.unreadable=nil
r:tick("vn-cancel")
r:tick("vn-save");r:tick()
disk[damaged]=saved
r:tick("vn-slot")
assert(disk[damaged]==saved and r.visible["vn-panel"] and not r.visible["vn-confirm"],
       "First write must not replace a slot filled while the page was open")
assert(r.labels["vn-notice"]=="存档已变化，请重新选择" and r.bitmaps["vn-photo-1"]=="pixels@station")
r:tick("vn-slot")
assert(r.visible["vn-confirm"])
local concurrent=disk[slot]
disk[damaged]=concurrent
r:tick("vn-confirm-yes")
assert(disk[damaged]==concurrent and r.visible["vn-panel"] and not r.visible["vn-confirm"],
       "Obsolete overwrite confirmation changed a newer save")
r:tick("vn-slot");r:tick("vn-confirm-yes")
assert(disk[damaged]~=concurrent and not r.visible["vn-panel"])
disk[damaged]=nil
local again=open()
again:tick("vn-continue")
assert(again.watch.story.node=="quiet" and again.watch.variables.clues==1)
again:tick("vn-history")
assert(again.rows["vn-lines"]==2)
again.selected["vn-lines"]=2
again:tick("vn-relisten")
assert(again.channels["test-voice"].playCount==1)
again:tick("vn-jump")
assert(again.watch.story.node=="pan" and again.watch.variables.clues==0)
again:tick("vn-settings")
again:tick("vn-voice-less")
again:tick("vn-back")
assert(math.abs(again.channels["test-voice"].volume-.72)<.0001)
local third=open()
third:tick("vn-start")
assert(math.abs(third.channels["test-voice"].volume-.72)<.0001)
local quick=disk[prefix.."-quick"]
quick[8][1][2]="wrong type"
third:tick("vn-quickload")
assert(third.watch.story.node=="pan" and third.watch.variables.clues==0)

-- Identical time samples, different measured RMS. A voiced line keeps talking
-- past the last glyph. Silence and an ended voice both close the mouth.
disk={}
local talk=open(function(book)
    book.cast.guide.mouth={expression="talk",threshold=.02,peak=.1,peakExpression="smile"}
    book.player.blip={entity="tick",volume=.32,interval=.05}
    book.nodes[1].audio[1].duration=5
end)
talk:tick("vn-start")
local function variant()
    for _,row in ipairs(talk.layers) do
        if row[1]=="pose" and row[2]=="face" then return row[7] end
    end
end
local voice=talk.channels["test-voice"]
talk:tick(nil,.22)
assert(variant()==0 and not talk.channels.tick)
voice.level=.05; talk:tick(nil,0)
assert(variant()==2, "Speech gate ignored actual RMS")
voice.level=.12; talk:tick(nil,2)
assert(variant()==3, "A loud syllable must still animate after text reveal")
voice.playing=false;talk:tick()
assert(variant()==0)
talk:tick("vn-hotspot-1");talk:tick(nil,.08);talk:tick(nil,.02);talk:tick(nil,.06)
assert(talk.channels.tick.playCount==2 and math.abs(talk.channels.tick.volume-.32)<.001)
talk:tick("vn-next")
assert(talk.channels.tick.playCount==2, "Manual reveal must not emit a blip")

disk={}
local function timed(book)
    book.nodes[1].audio={
        {entity="music",channel="bgm",volume=.5},
        {entity="test-voice",channel="voice",start=.1,duration=.2,volume=.9,fadeSeconds=.08},
        {entity="tail",channel="voice",start=.45,duration=.12,volume=.7},
        {entity="test-voice",channel="voice",start=.6,duration=.3,volume=.6},
        {entity="test-voice",channel="voice",start=.7,duration=.05,volume=.8},
    }
end
local limited=open(timed)
local track=limited:find("test-voice")
track.startOffsetSeconds=.035
limited:tick("vn-start")
assert(not track.playing)
limited:tick(nil,.1)
assert(track.playing and limited.channels.music.playing)
limited:tick(nil,.2)
assert(not track.playing and limited.channels.music.playing,"A finite clip played past its end")
limited:tick(nil,.15)
assert(limited.channels.tail.playing)
limited:tick(nil,.15)
assert(track.playing and not limited.channels.tail.playing)
limited:tick(nil,.1)
assert(track.playCount==3)
limited:tick(nil,.06)
assert(not track.playing,"A previous voice resurrected")
limited:tick("vn-history");limited.selected["vn-lines"]=1;limited:tick("vn-relisten")
assert(track.playCount==4 and track.playing and track.lastOffset==.035)
limited:tick(nil,.22)
assert(not track.playing and not limited.channels.tail.playing,"History overran the first take")
limited:tick(nil,.13)
assert(limited.channels.tail.playing and limited.channels.tail.playCount==2,"History dropped the second take")
limited:tick("vn-back")
assert(not limited.channels.tail.playing and limited.channels.music.playCount==1)
assert(not pcall(open,function(book) timed(book);book.nodes[1].audio[5].duration=86400 end))

disk={}
local function translated(book)
    book.player.richText=true
    book.localization={source="en",languages={{id="en",name="English"},{id="it",name="Italiano",table="translated"}},
                       labels={open="Start"}}
    book.nodes[1].choices[1].when={lit=true}
    book.nodes[1].choices[2].id="wait"
    book.nodes[2].movie={asset="assets:/short.mp4",entity="song",skippable=false}
end
local t=open(translated)
t:tick("vn-settings");t:tick("vn-language-next")
assert(t.labels["vn-heading"]=="Lingua" and t.labels.open=="Inizia")
t:tick("vn-back");t:tick("vn-start")
assert(t.rows.choices==0)
t:tick(nil,2)
assert(t.rows.choices==1 and t.labels["vn-option-1"]=="Aspetta" and t.labels["vn-text"]=="Indizi: 0")
t:tick("vn-hotspot-1");t:tick()
assert(t.video=="playing" and t.channels.song.playing)
t:tick("vn-video-toggle");t:tick("vn-video-skip")
assert(t.video=="paused" and t.channels.song.paused and t.visible["vn-cinema"])
t:tick("vn-video-toggle");t.video="ended";t:tick()
assert(not t.visible["vn-cinema"] and not t.channels.song.playing)
t:tick(nil,3); t:tick("vn-history")
assert(t.labels["vn-said-1"]=="Chiave 1" and t.labels["vn-said-2"]=="Indizi: 0")
local reopened=open(translated)
assert(reopened.labels["vn-book"]=="Ultimo treno")
reopened:tick("vn-continue");reopened:tick(nil,2)
assert(reopened.labels["vn-text"]=="Chiave 1")
reopened:tick("vn-settings");reopened:tick("vn-language-next");reopened:tick("vn-back")
assert(reopened.labels["vn-text"]=="A key under the lamp.")

-- A naturally completed line is part of the saved state even if the
-- current language is longer or the next session has a slower typewriter.
disk={}
local natural=open(translated)
natural:tick("vn-settings");natural:tick("vn-language-next");natural:tick("vn-back")
natural:tick("vn-start");natural:tick(nil,.2)
natural:tick("vn-quicksave");natural:tick()
assert(not disk[prefix.."-quick"][6] and natural.rows.choices==0)
natural:tick(nil,.2)
assert(natural.labels["vn-text"]=="Indizi: 0" and natural.rows.choices==1)
natural:tick("vn-quicksave");natural:tick()
natural:tick("vn-settings");natural:tick("vn-speed-less");natural:tick("vn-back")
assert(natural.rows.choices==1,"Slowing the typewriter withdrew a completed line")
natural:tick("vn-settings");natural:tick("vn-language-next");natural:tick("vn-back")
local across=open(translated)
across:tick("vn-start");across:tick("vn-quickload")
assert(across.labels["vn-text"]=="One last train." and across.rows.choices==1,
       "Loading a complete short translation hid choices in the longer language")
assert(across.watch.story.seconds==.4 and disk[prefix.."-quick"][6])
across:tick("vn-hotspot-1")
assert(across.video=="playing")
across.video="ended";across:tick()
across:tick("vn-rollback")
assert(across.labels["vn-text"]=="One last train." and across.rows.choices==1)
assert(across.watch.story.seconds==.4 and across.watch.variables.clues==0)

-- A return to the same node can change the selected branch without
-- changing the row count. Do not reuse the previous visit's mapping.
disk={}
local cycle=open(function(book)
    book.nodes[1].choices={
        {text="First",id="first",when={lit=false},next="pan",set={lit=true}},
        {text="Second",id="second",when={lit=true},next="quiet"}
    }
end)
cycle:tick("vn-start");cycle:tick(nil,1)
assert(cycle.rows.choices==1 and cycle.labels["vn-option-1"]=="First")
cycle.selected.choices=1
cycle:tick("vn-choose");cycle:tick(nil,1)
assert(cycle.rows.choices==1 and cycle.labels["vn-option-1"]=="Second")
cycle:tick("vn-choose");assert(cycle.watch.story.node=="quiet")
cycle:tick("vn-rollback");cycle:tick("vn-rollback")
assert(cycle.rows.choices==1 and cycle.labels["vn-option-1"]=="First")

-- A gallery is an isolated rehearsal. Restarts are real audio edges, not
-- samples at the following tick. Seeking back must roll back local values.
disk={}
local function memories(s)
    s.player.richText=true
    s.skin.layout={boxes={actors={.1,.1,.4,.8}}}
    s.nodes[1].text="First: {clues}"
    s.nodes[2].text="Second: {clues}"
    s.nodes[2].set={clues={op="+=",value=1}}
    s.gallery={{id="once",type="scene",asset="assets:/cover.png",node="pan"}}
end
local solo=open(memories)
solo:tick("vn-gallery");solo:tick("vn-tab-scene");solo.selected["vn-shelf"]=1
solo:tick("vn-entry");solo:tick(nil,.3)
local soloVoice=solo.channels["test-voice"]
assert(soloVoice and soloVoice.playCount==1)
solo:tick("vn-scene-restart",.05);solo:tick(nil,.05)
assert(soloVoice.playCount==2,"Scene replay did not restart voice")
assert(solo.layers[#solo.layers-1][1]=="frame","Gallery lost cast framing")
solo:tick("vn-back")
assert(not next(disk) and not soloVoice.playing)
local function series(s)
    memories(s)
    s.gallery[1].node=nil
    s.gallery[1].sequence={"pan","quiet","signal"}
end
local play=open(series)
play:tick("vn-gallery");play:tick("vn-tab-scene");play.selected["vn-shelf"]=1
play:tick("vn-entry");play:tick(nil,.35)
assert(play.labels["vn-scene-line"]:find("First: 0",1,true))
local shown=play.layers
play:tick("vn-scene-pause");play:tick(nil,90)
assert(play.channels["test-voice"].paused and play.layers==shown)
play:tick("vn-scene-pause")
assert(not play.channels["test-voice"].paused)
play:tick("vn-scene-next")
assert(play.labels["vn-scene-line"]:find("Second: 1",1,true))
play:tick("vn-scene-prev")
assert(play.labels["vn-scene-line"]:find("First: 0",1,true))
play:tick(nil,20)
assert(play.labels["vn-scene-line"]:find("Second: 1",1,true))
play:tick("vn-scene-next");play:tick(nil,.15)
assert(play.layers[#play.layers][1]=="transition" and play.layers[#play.layers][2]=="dissolve")
play:tick("vn-scene-restart")
assert(play.labels["vn-scene-line"]:find("First: 0",1,true))
play:tick("vn-back");play:tick("vn-back")
assert(not next(disk) and play.visible["vn-title"],"Gallery wrote progress")
play:tick("vn-start");assert(play.watch.variables.clues==0)
for _,list in ipairs({{},{"pan","missing"},{"pan",false}}) do
    assert(not pcall(open,function(s) series(s); s.gallery[1].sequence=list end))
end

disk={}
local custom=open(function(book)
    book.skin.root="dialogue"
    book.skin.layout={targets={dialog="backing",choices="branch"},fontScale=1.5,panelOpacity=.55}
end)
assert(custom.style["vn-text/font-scale"]==1.5 and custom.style["backing/background-opacity"]==.55,
       "Story style factors not applied to custom targets")
assert(custom.visible.dialogue==false and custom.visible.branch==false and custom.visible.dialog==nil)
custom:tick("vn-start");custom:tick(nil,3)
assert(custom.rows.branch==2 and custom.visible.branch and custom.rows.choices==nil)
custom:tick("vn-hide-ui")
assert(not custom.visible.dialogue and not custom.visible.branch)
custom:tick("vn-back")
assert(custom.visible.dialogue and custom.visible.branch)
custom.selected.branch=2
custom:tick("vn-choose")
assert(custom.watch.story.node=="quiet" and not custom.visible.branch)
for _,style in ipairs({{fontScale=.1},{panelOpacity=1.01},{fontScale=false}}) do
    assert(not pcall(open,function(book) book.skin.layout=style end))
end

-- The binding accepts at most 1,024 elements in each dense array. Large
-- read lists continue in bounded pages, keyed by stable node identity.
local function longBook(book)
    local members=book.chapters[1].scenes[1].nodes
    for i=1,1410 do
        local key="line"..i
        members[#members+1]=key
        book.nodes[#book.nodes+1]={id=key,text=key,duration=.1,preset="dusk",speaker="Me",next="pan"}
    end
    book.start="line1410"
end
local file={1,"last-platform",2,{},{},{},{},{{},{}}}
for i=1,512 do file[4][i]="line"..i end
for i=1,512 do file[8][1][i]="line"..(512+i) end
for i=1,385 do file[8][2][i]="line"..(1024+i) end
disk={[prefix.."-global"]=file}
local long=open(longBook)
long:tick("vn-start");long:tick(nil,1)
local progress=disk[prefix.."-global"]
assert(progress[8] and #progress[4]==512 and #progress[8][1]==512 and progress[8][2][386]=="line1410",
       "Read flags past the first page were lost")
local repeated=open(longBook)
repeated:tick("vn-start");repeated:tick("vn-skip-read");repeated:tick(nil,.2)
assert(repeated.watch.story.node=="pan","Read-only skip did not find a later page")

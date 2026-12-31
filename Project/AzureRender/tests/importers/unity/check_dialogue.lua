dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
local labels,shown,classes,saves,seen,sound,poses={}, {}, {}, {}, {}, {}, {}
local shelf={chapters={1,2},title="cat"}
local stage={id="unity-dialogue",items={}}
for _,key in ipairs({"next","auto","back","replay"}) do
    table.insert(stage.items,{id=stage.id.."-"..key,op=key})
end
table.insert(stage.items,{id=stage.id.."-choice-1",op="choice",value=1})
local spec={stage=stage,order={"history"},shelves={history=shelf},cover={"hud"},rows=2,choices=1,
            messages={locked="locked",failure="error",replay="voice",read="done",next="next",complete="ok",
                resume="resume",level="level",accept="yes",back="back"},signals={tap={2}},conditionItems={}}
local data={environments={},skins={},voices={hello="clip",thanks="clip2"},text={title={en="Opening"},
       cat={en="Contents"},hello={en="Hi"},answer={en="reply"},thanks={en="welcome"}},chapters={
  {id="a",title="title",type="Opening",episode=1,rows={
      {op="ChangeLayout",args={"pen","1"}},
      {op="Text",text="hello",body=15,face=2,scale=1,speed=0,args={"1","0","0"}},
      {op="Selection",text="answer",to=4},
      {op="Text",text="thanks",body=0,face=1,scale=.5,args={"0","0","1"}}}},
  {id="b",type="Touch",requires="a",episode=2,rows={{op="Text",text="thanks",face=4,args={"0","0","0"}}}}
}}
datasets={canvas={novel=spec,actor={trigger="tap"},locale="en"},master=data}
self={}
function self:ui_text(key,v) assert(type(v)=="string") labels[key]=v end
function self:ui_visible(key,v) shown[key]=v end
function self:ui_class(key,name,v) classes[key.."/"..name]=v end
function self:ui_reset_scroll() end
function self:local_datetime() return "20261228090000" end
local p={level=function() return 1 end,story=function(k)return saves[k] end,
         seen=function(k)return seen[k] end,saveStory=function(v)for k,x in pairs(v)do saves[k]=x end return true end}
function p.complete(k,fields) seen[k]=true return p.saveStory(fields) end
Account={profile=p,text=function(key)return data.text[key] and data.text[key].en or key end,
    audio={stop=function(k)sound[k]=false end,playing=function(k)return sound[k]end,
        say=function(key)sound.voice=key return true end,cue=function()end},
    gear={preview=function(k)shown.item=k end,restore=function()shown.item=nil end},
    actor={pose=function(b,f,l,v)poses[#poses+1]={b,f,l,v}end,
           release=function()poses.left=true end,express=function(f,l,v)poses.side=v end}}
dofile("assets_public/importers/unity/runtime/unity_dialogue.lua")
local menu={id="list",shelf="history"}
local function tick(item,t)
    Dialogue.step(t or .1,function(key)return key==stage.id.."-"..(item or "") end)
end
Dialogue.init(function(m) shown.menu=m return true end)
Account.novel(menu)
assert(labels["list-episode-1"]:find("Opening") and classes["list-episode-2/locked"])
Account.novel(menu,{op="episode",value=2})
assert(not shown[stage.id] and not seen.b)
Account.novel(menu,{op="episode",value=1})
assert(shown[stage.id] and labels[stage.id.."-text"]=="Hi" and sound.voice=="hello")
assert(poses[#poses][4] and shown.item=="pen")
tick("next")
assert(shown[stage.id.."-replies"] and labels[stage.id.."-choice-1"]=="reply")
tick("choice-1")
assert(labels[stage.id.."-text"]=="welcome" and not poses[#poses][4])
tick("back")
assert(not shown[stage.id] and poses.left and not shown.item and not seen.a)
Account.novel(menu,{op="episode",value=1})
assert(labels[stage.id.."-text"]=="welcome")
tick("next")
assert(seen.a and not shown[stage.id] and shown.menu==menu)
assert(Dialogue.signal("tap") and sound.voice=="thanks" and poses.side)
sound.voice=false
tick(nil,4)
assert(not poses.side and not shown["unity-voice-line"])

-- Fresh entry speaks first, then restores the unfinished route. Subsequent visits skip onboarding.
seen.a=nil
spec.signals.entry={1}
spec.signals.firstOpen={1}
spec.signals.open={1}
local busy=false
function Account.actor.greet() busy=true end
function Account.actor.busy() return busy end
Dialogue.arrive()
assert(busy and sound.voice=="hello" and not Dialogue.active())
sound.voice=false
tick(nil,2)
sound.voice=false
tick(nil,2)
assert(not Dialogue.active())
busy=false
tick(nil,2)
assert(Dialogue.active() and labels[stage.id.."-text"]=="Hi")
tick("back")
assert(not Dialogue.active())
seen.a=true
Dialogue.arrive()
busy=false
sound.voice=false
tick(nil,2)
sound.voice=false
tick(nil,2)
assert(not Dialogue.active())

-- Exercise actual menu/voice callbacks with a serialized visit record.
dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_conversation.lua")
local config={idle={lo=1,hi=1,reset=2,limit=2,chance=100},reactions={},interval=100,
    choice={ramp=1,seconds=5,maximum=1},welcome={first="first",same="return",milestone=100,
    pools={first={2},["return"]={2}}}}
datasets.canvas.actor.conversation=config
data.chapters[3]={id="talk",type="Small",timing="Break",rows={{op="Text",text="thanks"}},args={"100","100"}}
spec.signals.interlude={3}
spec.signals.idle={2}
spec.signals.reflect={1}
function p.pending()return 8 end
local enabled=false
function Account.setting(key) return key=="selfTalk" and enabled end
saves["login/stamp"]=self:local_datetime()
Dialogue.init(function(m)shown.menu=m return true end)
Dialogue.arrive()
assert(not busy and sound.voice=="thanks" and saves["login/count"]==1)
sound.voice=false
tick(nil,2)
Dialogue.ambient(7,"rest",true)
assert(not sound.voice)
enabled=true
Dialogue.ambient(3,"work",true)
Dialogue.ambient(2,"rest",false)
assert(not sound.voice)
Dialogue.ambient(.1,"rest",true)
assert(sound.voice=="thanks" and not Dialogue.active())
sound.voice=false
tick(nil,2)
assert(Dialogue.interact("tap") and Dialogue.active())
tick("next")
assert(seen.talk and not Dialogue.active())
assert(not Dialogue.interact("tap"))
Dialogue.offer(true)
assert(Dialogue.interact("tapBreak"))
tick("back")
assert(not Dialogue.interact("tapBreak"))

-- Click gates must survive automatic playback. A skip can finish a timed hint
-- but cannot accept the interaction or a branch for the reader.
dofile("assets_public/importers/unity/runtime/runtime_direction.lua")
spec.directions={opacitySteps=32,prompt="guide",focus={Hint={id="spot",duration=2,frames=10}}}
for _,op in ipairs({"skip","approach"}) do
    table.insert(stage.items,{id=stage.id.."-"..op,op=op})
end
local intro={id="intro",episode=1,rows={
    {op="Text",text="hello",args={"1","1.25","0"}},{op="ReadNextForScript"},
    {op="Hint"},{op="Text",text="thanks",args={"0","1","0"}}}}
assert(Dialogue.play(intro,nil,true,true))
assert(not shown["unity-dialogue-card"] and shown["unity-dialogue-skip"] and not sound.voice)
tick(nil,1)
assert(shown["unity-dialogue-card"] and sound.voice=="hello")
tick(nil,4)
sound.voice=false
tick(nil,1)
assert(not shown.guide)
tick(nil,.3)
assert(shown.guide and shown.tap and not shown["unity-dialogue-skip"])
tick("next")
tick("skip")
tick(nil,60)
assert(shown.guide and not shown.spot)
Dialogue.step(.1,function(key) return key=="tap" end)
assert(shown.spot and not shown.guide and not shown.tap)
tick("skip")
assert(not shown.spot and sound.voice=="thanks" and shown["unity-dialogue-card"])
sound.voice=false
tick(nil,2)
assert(seen.intro and not Dialogue.active() and shown.tap and not classes["hud/modal-covered"])
assert(Dialogue.play(intro,menu,true,false))
tick("skip")
tick("next")
assert(shown.guide)
tick("approach")
assert(shown.spot)
Dialogue.step(.1,function() return false end,true)
assert(not shown[stage.id] and not shown.spot and not classes["hud/modal-covered"] and shown.menu==menu)

-- Popups and timer sessions own input. Reconnect once at idle, skip greeting
-- and never reopen immediately when the user has just backed out.
local ix=4
local permitted=false
local last={id="last",rows={{op="Text",text="hello",args={"0","0","0"}}}}
p.episodes={next=function()return last,ix end,allowed=function() return permitted end,
            reconnect=function()return permitted end}
datasets.canvas.actor.conversation=nil
spec.directions.room={warning=4,lost=5,opacity=.16,unstable=.19,filters={system=2500}}
spec.directions.room.signal={start=.1,stop=0}
local filtered,layer=nil,{}
function Account.audio.filter(values) filtered=values and values.system end
function self:set(component,field,value) layer[component.."."..field]=value end
function Account.actor.greet() error("No greeting when disconnected") end
dofile("assets_public/importers/unity/runtime/unity_dialogue.lua")
Dialogue.init(function()return true end)
assert(layer["azure.screen-noise.opacity"]==.16 and layer["azure.screen-move.unstable"]==.19)
assert(filtered==2500 and not Dialogue.disconnected())
assert(Dialogue.play(intro,menu,true,false))
assert(not filtered and layer["azure.screen-noise.opacity"]==0)
ix=5
tick("back")
assert(Dialogue.disconnected() and filtered==2500 and layer["azure.screen-move.unstable"]==0)
assert(layer["azure.screen-signal.ratio"]==.1 and layer["azure.screen-noise.opacity"]==0)
Dialogue.arrive()
assert(not Dialogue.signal("tap"))
local function free()return false end
assert(not Dialogue.step(1,free,false,true))
permitted=true
assert(not Dialogue.step(1,free,false,false))
assert(Dialogue.step(1,free,false,true) and Dialogue.active() and not filtered)
assert(layer["azure.screen-signal.ratio"]==0)
assert(Dialogue.step(1,free,true,true) and filtered==2500)
assert(layer["azure.screen-signal.ratio"]==.1)
assert(not Dialogue.step(1,free,false,true))
assert(Dialogue.interact("tap") and Dialogue.active())
ix=6
tick("next")
assert(seen.last and not Dialogue.active() and not filtered and not Dialogue.disconnected())
assert(layer["azure.screen-signal.ratio"]==0)

-- A first-run source that explicitly skips the greeting starts the tutorial
-- immediately. Playing the same story in the archive uses the score instead.
seen.a=nil
p.episodes=nil
spec.directions.room.tutorial={chapter="a",track=2,fadeMs=1500}
datasets.canvas.music={}
local theme
function playlistSuspend(on,cue)theme=on and cue or nil end
dofile("assets_public/importers/unity/runtime/unity_dialogue.lua")
Dialogue.init(function()return true end)
Dialogue.arrive()
assert(Dialogue.active() and theme==spec.directions.room.tutorial and not busy)
tick("back")
assert(not Dialogue.active() and not theme)
assert(Dialogue.play(data.chapters[1],menu,true) and not theme)
tick("back")

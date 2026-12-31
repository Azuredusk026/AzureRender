-- A serialized voice cue can share an event with an interaction sound.
dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
dofile("assets_public/importers/unity/runtime/runtime_conversation.lua")
dofile("assets_public/importers/unity/runtime/runtime_mixer.lua")
local probe={cooldown=10,chance=45,choices={4,6,8}}
local function draw(value) return function()return value end end
assert(not Conversation.motion(probe,false,99,draw(0)))
assert(not Conversation.motion(probe,true,9.99,draw(0)))
assert(not Conversation.motion(probe,true,10,draw(.45)))
assert(Conversation.motion(probe,true,10,draw(0))==4)
assert(Conversation.motion(probe,true,10,draw(.44))==6)
assert(Conversation.motion({choices={3}},false,0,draw(.5))==3)

local events,patch={},{}
local node={}
function node:get(_,k) return k=="state" and "ready" or 0 end
function node:set(_,k,v) self[k]=v end
function node:audio_stop() self.play=false end
function node:try_audio_play() self.play=not self.failed return self.play end
function node:audio_playing() return self.play end
function node:take_animation_events() local out=events events={} return out end
function node:set_animation_parameters(rows)for _,v in ipairs(rows)do patch[v[1]]=v[2] end end
local graph={channels={voice="speaker"},groups={voice=1},cues={},loops={}}
local mixer=Mixer.open(graph,{voices={hello="sample.ogg"}},{},function()return node end,function()return 50 end)
assert(mixer.voiceAge()>10 and mixer.say("hello") and mixer.voiceAge()==0)
mixer.advance(2.25)
assert(mixer.voiceAge()==2.25)
node.failed=true
assert(not mixer.say("hello") and mixer.voiceAge()==2.25)
local hits,sounds=0,0
local actor=Actor.open({node="body",input="state",gestures={},moves={},
    events={laugh={effect="rustle",voice=probe}},phases={rest={state="ready",value=1}},
    stage={state="story",value=7}},function()return node end,{},
    {effect=function(id)assert(id=="rustle")sounds=sounds+1 end})
actor.voiceCue=function(rule)assert(rule==probe) hits=hits+1 end
events={{"laugh"},{"other"}}
actor.step(.01,"rest")
assert(hits==1 and sounds==1)
actor.enter()
events={{"laugh"}}
actor.step(.01,"rest")
assert(hits==1 and sounds==2)

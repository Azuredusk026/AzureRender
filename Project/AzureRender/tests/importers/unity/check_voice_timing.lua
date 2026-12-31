dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
dofile("assets_public/importers/unity/runtime/runtime_conversation.lua")
local plan={event="voiceAt",command="clip",timeout=12,skip=-1,after=-1,reset=.35,
    tracks={["7"]={value=7,state="intro",duration=1,
      markers={["2"]={state="mark",clip=9,ordinal=3,seconds=.25}}}}}
local state,events,patch="idle",{},{ }
local node={}
function node:get()return state end
function node:set_animation_parameters(rows) for _,row in ipairs(rows) do patch[row[1]]=row[2] end end
function node:take_animation_events() local out=events events={} return out end
local spec={input="mode",node="role",gestures={},phases={rest={value=1,state="idle"}},
    events={},moves={},click={value=8,state="tap",duration=2},greeting={value=91,state="arrive",duration=1}}
local actor=Actor.open(spec,function()return node end,{},nil)
local api=Conversation.timing(plan)
actor.timing=api
local mark={"voiceAt","orig",3,.25,2,0,"",true,"{}",0,"mark",.25,.25,9}
local row={op="clip",body=7,args={"2","0"}}
assert(not api.applies({op="clip",body=-1}) and not api.applies({op="unknown",body=7}))
assert(api.applies(row) and not api.after(row) and api.after({args={"2","-1"}}))
local count=0
local function say()count=count+1 end
local function frame(dt,sample)
    events=sample and {sample} or {}
    actor.step(dt,"rest",false)
end
api.start(row,say)
frame(.01,mark)
assert(count==0 and actor.busy() and patch.mode==7)
state="intro"
frame(.1)
state="mark"
for k,v in pairs({[1]="unrelated",[3]=1,[5]=1,[11]="intro",[13]=.08,[14]=8}) do
    local copy={table.unpack(mark)}
    copy[k]=v
    frame(.02,copy)
    assert(count==0)
end
frame(.1,mark)
frame(.1,mark)
assert(count==1 and api.active())
frame(.9)
assert(count==1 and not api.active() and not actor.busy() and patch.mode==1)
api.start(row,say)
frame(.1)
frame(13)
assert(not api.active() and count==1 and patch.mode==1)
api.start(row,say)
frame(.1)
actor.cancelSpeech()
frame(.1,mark)
assert(not api.active() and count==1 and patch.mode==1)
actor.greet()
api.start(row,say)
frame(.01)
assert(patch.mode==91)
state="arrive"
frame(.01)
assert(patch.mode==7)
state="intro"
frame(.5)
state="mark"
frame(.5,mark)
assert(count==2)
frame(.6)
assert(not api.active() and patch.mode==1)

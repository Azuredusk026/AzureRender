dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
local patch,events,writes,prop,noise={},{},{},{},{}
local actors={}
local function find(id)
    if actors[id] then return actors[id] end
    local node={state="IDLE"}
    function node:get(_,field) assert(field=="state") return node.state end
    function node:set(_,field,value) writes[id.."/"..field]=value end
    function node:take_animation_events() local q=events events={} return q end
    function node:set_animation_parameters(values)
        patch[id]=patch[id] or {}
        for _,q in ipairs(values) do patch[id][q[1]]=q[2] end
    end
    function node:set_linked_animation_parameters(nodes,values)
        node:set_animation_parameters(values)
        for _,entry in ipairs(nodes) do find(entry):set_animation_parameters(values) end
    end
    actors[id]=node
    return node
end
local spec={node="body",input="mode",phases={work={value=1,state="WRITE"},rest={value=2,state="IDLE"}},
 moves={work={value=3,state="MOVE",duration=.4},rest={value=4,state="BACK",duration=.6}},
 gestures={work={{trigger="Sip",value=7,delay=.5,cooldown=5}},rest={{trigger="Page",value=8,delay=4,cooldown=5}}},
 click={value=5,state="WAVE",duration=.7},farewell={value=6,state="BYE",duration=.8},
 greeting={value=9,state="HELLO",trigger="Start",duration=1,finish="Done"},
 events={take={carry=true},put={carry=false},pen={hidden={"room"},joint={role="tool",visible=true}},
         layout={group={nodes={"keyboard","note"},parameter="Swap",value=3}},drink={effect="sip"}},
 face="expression",look="focus",talk="speaking"}
local active=Actor.open(spec,find,{hold=function(b)prop.cup=b end,visible=function(k,b)prop[k]=b end},
    {effect=function(name) noise[name]=true end})
local actor=find("body")
active.step(.1,"rest")
assert(patch.body==nil, "Delay the first gesture until its source cooldown")
active.step(.1,"work")
assert(patch.body.mode==3)
actor.state="MOVE"
events={{"layout"}}
active.step(.45,"work")
assert(patch.keyboard.Swap==3 and patch.note.Swap==3 and patch.body.mode==1)
actor.state="WRITE"
events={{"pen"}}
active.step(.6,"work")
assert(prop.tool and writes["room/visible"]==false and patch.body.Sip and patch.body.mode==7)
events={{"take"},{"drink"}}
actor.state="SIP"
active.step(.1,"work")
assert(prop.cup and noise.sip)
events={{"put"}}
active.step(.1,"work")
assert(not prop.cup)
actor.state="WRITE"
active.step(.1,"work")
assert(patch.body.mode==1)
active.step(.1,"rest")
assert(patch.body.mode==4)
actor.state="BACK"
active.step(.7,"rest")
assert(patch.body.mode==2)
actor.state="IDLE"
active.step(.1,"rest",true)
assert(patch.body.mode==5)
actor.state="WAVE"
active.step(.8,"rest")
assert(patch.body.mode==2)
active.pose(13,4,.7,true)
active.step(.2,"work")
assert(patch.body.mode==13 and patch.body.speaking and patch.body.expression==4 and patch.body.focus==.7)
active.release()
assert(not patch.body.speaking)
active.greet()
actor.state="HELLO"
active.step(1.1,"rest")
assert(patch.body.Start and patch.body.Done and patch.body.mode==2)
active.finish()
assert(patch.body.mode==6)
actor.state="BYE"
assert(not active.step(.2,"work") and active.step(.65,"work"))

spec.mouth="power"
spec.stage={state="STORY",value=0,trigger="Enter"}
local service=Actor.open(spec,find,{hold=function(b)prop.cup=b end,visible=function(k,b)prop[k]=b end},
    {effect=function(name) noise[name]=true end})
service.express(3,.8,true,.4)
assert(patch.body.power==1 and patch.body.speaking and not service.busy())
actor.state="IDLE"
service.step(.2,"rest")
assert(patch.body.focus>.3 and patch.body.focus<.5)
service.step(.2,"rest")
assert(patch.body.focus==.8)
service.express(0,0,false)
assert(patch.body.power==0)
service.enter()
assert(patch.body.Enter and patch.body.mode==0 and service.busy())
service.release()
assert(not service.busy())

-- A cooling action must not block the next eligible gesture.
spec.gestures.rest={{value=11,delay=.2,cooldown=20},{value=12,delay=.2,cooldown=1}}
actor.state="IDLE"
local rotation=Actor.open(spec,find,{},{})
rotation.step(.25,"rest")
assert(patch.body.mode==11)
local function landed()
    actor.state="GESTURE"
    rotation.step(.2,"rest")
    actor.state="IDLE"
    rotation.step(.2,"rest")
    rotation.step(.25,"rest")
end
landed()
assert(patch.body.mode==12)
landed()
rotation.step(1,"rest")
assert(patch.body.mode==12)

-- Source talk flag gates the real envelope. During gaps the animated layer is
-- suppressed without sending another trigger or interrupting a gaze transition.
local peak=0
local metered=Actor.open(spec,find,{}, {voiceEnvelope=function()return peak end})
metered.pose(8,4,.7,true,.4)
assert(patch.body.power==0 and patch.body.speaking)
peak=.2
metered.step(.1,"rest")
assert(patch.body.power==1 and patch.body.mode==8 and patch.body.focus>.17)
peak=.1
metered.step(.1,"rest")
assert(patch.body.power>0 and patch.body.power<1 and patch.body.focus>.34)
peak=0
metered.step(.1,"rest")
assert(patch.body.power==0 and patch.body.speaking)
metered.pose(nil,nil,nil,false)
peak=.4
metered.step(.15,"rest")
assert(patch.body.power==0 and not patch.body.speaking)
metered.release()
metered.express(1,.1,true)
metered.step(.05,"rest")
assert(patch.body.power==1)
metered.express(1,.1,false)
assert(patch.body.power==0)

-- A story can seek the linked desk to a held pose while the world keeps its phase.
spec.objects={nodes={"keyboard","note"},parameter="Swap",initial="Open",
    targets={layout="Flat"},modes={Open=-2,Flat=-1},props={["1"]="pen",["2"]="take"}}
spec.clear={"put","down"}
spec.events.down={shown={"room"},joint={role="tool",visible=false}}
local story=Actor.open(spec,find,{hold=function(b)prop.cup=b end,visible=function(k,b)prop[k]=b end},{})
actor.state="IDLE"
events={{"layout"}}
story.step(.1,"rest")
story.enter()
assert(not prop.cup and not prop.tool)
assert(not story.layout("missing") and story.layout("Open"))
assert(patch.keyboard.Swap==-2 and patch.note.Swap==-2)
story.pose(1)
assert(prop.tool and not prop.cup and writes["room/visible"]==false)
events={{"down"}}
story.step(.1,"rest")
story.pose(1)
assert(not prop.tool,"Repetition must respect the later release marker")
story.release()
assert(patch.keyboard.Swap==-1 and patch.note.Swap==-1 and prop.cup and not prop.tool)
assert(not story.layout("Open"),"The inactive reader must not take over the desk")
story.enter()
story.layout("Open")
story.release()
assert(patch.keyboard.Swap==-1 and patch.note.Swap==-1)

-- Immediate playback cancels a pending story trigger, even on the same tick.
local plays={}
function actor:play_animation_state(state,fields)
    plays[#plays+1]=state
    self.state=state
    self:set_animation_parameters(fields)
end
spec.objects.entryStates={["1"]="Desk/WRITE",["2"]="IDLE"}
spec.triggers={["1"]="StartWrite"}
story.enter()
story.pose(nil,4)
story.pose(1,5,.4,true)
assert(#plays==1 and plays[1]=="Desk/WRITE" and prop.tool)
assert(patch.body.mode==1 and patch.body.Enter==false and patch.body.StartWrite==false)
assert(patch.body.expression==5 and patch.body.focus==.4 and patch.body.speaking)
story.pose(1)
assert(#plays==1 and patch.body.StartWrite)
story.release()
assert(#plays==2 and plays[2]=="IDLE" and prop.cup and not prop.tool)
story.enter()
story.pose(9)
story.pose(1)
assert(#plays==2 and patch.body.mode==1, "An unbound first cue consumes the immediate entry")
story.release()
assert(#plays==3 and plays[3]=="IDLE")

spec.defaultEase=6
local look=Actor.open(spec,find,{}, {})
look.pose(nil,0,1,false,1,0)
look.step(.5,"rest")
assert(math.abs(patch.body.focus-.75)<1e-8)
look.pose(nil,0,0,false,1,2)
look.step(.5,"rest")
assert(math.abs(patch.body.focus-.75*math.cos(math.pi/4))<1e-8)
look.step(.5,"rest")
assert(patch.body.focus==0)
look.express(0,1.4,false,2,1)
look.step(1,"rest")
assert(math.abs(patch.body.focus-.7)<1e-8)

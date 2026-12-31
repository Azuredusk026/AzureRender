-- The prop callback must update linked parts once and reset mutually exclusive triggers.
dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
local calls,events,actors={},{},{}
local function node(id)
    if actors[id] then return actors[id] end
    local n={id=id}
    function n:get() return "rest" end
    function n:take_animation_events() local t=events events={} return t end
    function n:set(_,k,v) calls[#calls+1]={id,k,v} end
    function n:set_animation_parameters(patch) calls[#calls+1]={id,"patch",patch} end
    function n:set_linked_animation_parameters(tail,patch) calls[#calls+1]={id,"linked",patch,tail} end
    function n:play_animation_state(state,patch) calls[#calls+1]={id,state,patch} end
    actors[id]=n
    return n
end
local spec={node="hero",gestures={rest={}},input="move",phases={rest={state="rest",value=1}},
    events={stand={animator={nodes={"seat"},fields={{"Lean",false},{"Type",10}},state="forward"}},
            spin={animator={nodes={"tool"},fields={},state="rolling"}},
            open={animator={nodes={"a","b","c"},fields={{"Start",true},{"End",false}}}}}}
local actor=Actor.open(spec,node,{}, {})
events={{"stand"},{"spin"},{"open"}}
actor.step(.01,"rest",false)
assert(#calls==3)
assert(calls[1][1]=="seat" and calls[1][2]=="forward" and calls[1][3][2][2]==10)
assert(calls[2][1]=="tool" and calls[2][2]=="state" and calls[2][3]=="rolling")
assert(calls[3][1]=="a" and calls[3][2]=="linked" and calls[3][3][1][2]==true)
assert(calls[3][3][2][2]==false and table.concat(calls[3][4],",")=="b,c")

spec.events.read={animator={nodes={"journal"},fields={},payload={turn=true}},shown={"journal"}}
spec.clear={}
spec.hidden={"journal"}
spec.stage={value=0,state="entry"}
spec.objects={initial="idle",targets={},props={}}
local book=Actor.open(spec,node,{}, {})
local function page(state)
    events={{"read",0,0,0,0,0,state}}
    book.step(.01,"rest",false)
end
calls={}
page("missing")
assert(#calls==0)
page("turn")
assert(calls[1][3]==true and calls[2][3]=="turn")
book.enter()
assert(calls[3][1]=="journal" and calls[3][3]==false)

spec.resetTriggers={"Joy","Sad"}
spec.triggers={["10"]="Joy",["11"]="Sad"}
spec.objects.entryStates={["10"]="smile"}
local grouped=Actor.open(spec,node,{}, {})
grouped.enter()
calls={}
local function readPose(index,number,joy,sad)
    local result={}
    for _,pair in ipairs(calls[index][3]) do
        assert(result[pair[1]]==nil)
        result[pair[1]]=pair[2]
    end
    assert(result.move==number and result.Joy==joy and result.Sad==sad)
end
grouped.pose(10)
readPose(1,10,false,false)
grouped.pose(11)
readPose(2,11,false,true)
grouped.pose(10)
readPose(3,10,true,false)
grouped.pose(20)
readPose(4,20,nil,nil)

local hand,position,frame=nil,0,"rest"
local rig=node("puppet")
function rig:get() return frame end
function rig:play_animation_state(state,fields) frame=state end
local propSpec={node="puppet",gestures={rest={}},input="move",phases=spec.phases,stage=spec.stage,
    objects={initial="idle",targets={},props={},entryStates={["7"]="bite",["1"]="rest"}},
    objectPoses={bite={role="box",index=2},again={role="box",index=3}},
    events={turn={parts={bite=3,again=0}}}}
local propGear={parts=function(role,nextIndex) hand,position=role,nextIndex end}
local player=Actor.open(propSpec,node,propGear,{})
player.enter()
player.pose(7)
assert(hand=="box" and position==2)
events={{[1]="turn",[11]="bite"}}
player.step(.01,"rest",false)
assert(position==3)
player.step(.01,"rest",false)
assert(position==3)
frame="again"
events={{[1]="turn",[11]="again"}}
player.step(.01,"rest",false)
assert(position==0)
frame="bite"
player.step(.01,"rest",false)
assert(position==2)
player.release()
assert(position==0 and frame=="rest")

-- A cut can skip the closing clip of a prop. Preserve each original pose once.
local function companion(id,initial)
    local n=node(id)
    n.state,n.restored=initial,0
    function n:get(component,key)
        assert(component=="azure.animator" and key=="state")
        return self.state
    end
    function n:play_animation_state(state,fields) self.state=state end
    function n:set(component,key,state)
        if component=="azure.animator" and key=="state" then
            self.state,self.restored=state,self.restored+1
        end
    end
    return n
end
local seat=companion("seat","ready")
local other=companion("other","raised")
local journal=companion("journal","intro")
spec.events.stand.animator.nodes={"seat","other"}
spec.events.turn={animator={nodes={"seat"},state="side",fields={{"Lean",false}}}}
local sequence=Actor.open(spec,node,{}, {})
sequence.enter()
events={{"stand"},{"turn"},{"read",0,0,0,0,0,"turn"}}
sequence.step(.01,"rest",false)
assert(seat.state=="side" and other.state=="forward" and journal.state=="turn")
sequence.release()
assert(seat.state=="ready" and other.state=="raised" and journal.state=="turn")
sequence.release()
assert(seat.restored==1 and other.restored==1 and journal.restored==1)
events={{"turn"}}
sequence.step(.01,"rest",false)
sequence.enter()
events={{"stand"}}
sequence.step(.01,"rest",false)
other.state="raised"
sequence.release()
assert(seat.state=="side" and seat.restored==2 and other.restored==1)
spec.greeting,spec.farewell={value=4},{value=5}
for _,stop in ipairs({"greet","finish"}) do
    local interrupted=Actor.open(spec,node,{}, {})
    interrupted.enter()
    events={{"stand"}}
    interrupted.step(.01,"rest",false)
    assert(seat.state=="forward")
    interrupted[stop]()
    assert(seat.state=="side" and other.state=="raised")
end

-- Intercept only the selected secondary Animator. The event travels through the mounted actor script.
local view=datasets.canvas
local actor=view.actor
local rows,current,delivered,links=0,{},0,0
local timeSteps,prepared=0,0
datasets.flow=nil
update(.01)
Account.actor.enter()
function Node:take_animation_events()
    if self.id~=actor.node then return {} end
    local nextEvents=current
    current={}
    return nextEvents
end
local set=Node.set
function Node:set(component,field,value)
    if self.id==subject and component=="azure.animator" and field=="state" then
        machine.select(value)
        delivered=delivered+1
    end
    return set(self,component,field,value)
end
function Node:play_animation_state(state,patch)
    if self.id==subject then
        machine.play(patch,state)
        delivered=delivered+1
    end
end
function Node:set_animation_parameters(patch)
    if self.id==subject then
        machine.patch(patch)
        delivered=delivered+1
    end
end
function Node:set_linked_animation_parameters(tail,patch)
    local seen={[self.id]=true}
    for _,node in ipairs(tail) do
        assert(not seen[node])
        seen[node]=true
    end
    if seen[subject] then
        links=links+1
        machine.patch(patch)
        delivered=delivered+1
    end
end
local function emit(sample)
    local before=delivered
    current={sample}
    Account.actor.step(.001,"rest",false)
    assert(#current==0 and delivered==before+1,sample[1])
end
local function tick()
    timeSteps=timeSteps+1
    return machine.advance(1/60)
end
for _,item in ipairs(program) do
    machine.reset()
    if entryPose then
        local state,_,seconds=tick()
        assert(state==entryPose.to and math.abs(seconds-entryPose.startSeconds-1/60)<1e-5,state)
    end
    if item.lead then
        emit(item.lead)
        for i=1,600 do if tick()==item.from then break end end
        assert(machine.sample()==item.from,item.from)
        prepared=prepared+1
    end
    emit(item.event)
    local state,clip,age=machine.sample()
    if item.direct then
        assert(age==0)
    else
        for i=1,120 do
            state,clip=tick()
            if state==item.state then break end
        end
    end
    assert(state==item.state and clip==item.clip,item.event[1].." "..state.." -> "..item.state)
    if item.transient then
        local renderer=data[subject]["azure.renderable"]
        assert(renderer.visible)
        Account.actor.release()
        assert(not renderer.visible)
        Account.actor.enter()
    end
    rows=rows+1
end
local interrupts=0
if showProp then
    local renderer=data[subject]["azure.renderable"]
    assert(not renderer.visible)
    current={showProp}
    Account.actor.step(.001,"rest",false)
    assert(renderer.visible)
    Account.actor.enter()
    assert(not renderer.visible)
    Account.actor.release()
    assert(not renderer.visible)
    interrupts=1
end
return string.format('{"rows":%d,"links":%d,"steps":%d,"leads":%d,"interrupts":%d}',
    rows,links,timeSteps,prepared,interrupts)

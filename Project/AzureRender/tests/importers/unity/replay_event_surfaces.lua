-- Play each state from its entry. Only the environment, audio and save store are test doubles.
local view=datasets.canvas
local actor=view.actor
local root=data[actor.node]["azure.animator"]
local dt=1/60
local active,received,count=nil,0,0
local poses,exits,events,ticks=0,0,0,0
function Node:set_animation_parameters(fields)
    if self.id==actor.node then machine.patch(fields) end
end
function Node:set_animation_parameter(key,kind,value)
    if self.id==actor.node then machine.patch({{key,value}}) end
end
function Node:play_animation_state(state,fields)
    if self.id==actor.node then root.state=machine.play(fields,state)
    else self:set("azure.animator","state",state) end
end
function Node:take_animation_events()
    if self.id~=actor.node then return {} end
    local rows=machine.events()
    for _,event in ipairs(rows) do
        local edits=(actor.events[event[1]] or {}).parts
        if edits then
            received=received+1
            local expected=assert(active.events[received])
            assert(event[1]==expected.name and event[3]==expected.ordinal and event[11]==active.name)
            assert(math.abs(event[12]-expected.seconds)<1e-4)
            count=expected.index
            events=events+1
        end
    end
    return rows
end
local function check(role,position)
    for name,control in pairs(controls) do
        local goal=name==role and position or 0
        local choice,visible=machine.surfaces(control.parameter)
        local ids=control.choices[goal+1]
        table.sort(visible)
        assert(goal==choice and table.concat(visible,",")==table.concat(ids,","),
            active.name.." "..control.parameter.." expected "..goal.." got "..choice)
    end
end
local function frame()
    time=time+dt
    root.state=machine.advance(dt)
    ticks=ticks+1
end
datasets.flow=nil
math.randomseed(99)
update(dt)
for _,test in ipairs(cases) do
    active,received,count=test,0,test.index
    Account.actor.enter()
    machine.reset()
    root.state=machine.select(test.name)
    check(nil,0)
    Account.actor.step(0,"rest",false)
    local frames=math.ceil((test.events[#test.events] or {seconds=0}).seconds/dt)+2
    for i=1,frames do
        frame()
        check(test.role,count)
        if i==1 then poses=poses+1 end
        if received==#test.events then break end
        Account.actor.step(dt,"rest",false)
    end
    assert(received==#test.events,"Skipped a prop event in "..test.name)
    Account.actor.release()
    frame()
    check(nil,0)
    exits=exits+1
end
local cells=0
for role,control in pairs(controls) do
    for _,variant in ipairs(control.variants) do
        Account.gear.variant(role,variant.index)
        for i=1,control.stride do
            Account.gear.parts(role,i)
            frame()
            check(role,variant.offset+i)
            cells=cells+1
        end
        Account.gear.parts(role,0)
        Account.gear.variant(role,nil)
        frame()
        check(nil,0)
    end
end
return string.format('{"poses":%d,"exits":%d,"events":%d,"frames":%d,"cells":%d}',poses,exits,events,ticks,cells)

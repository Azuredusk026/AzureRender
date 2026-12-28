-- Restore each legal dialogue or choice checkpoint against a reset native Animator.
-- Only the body animation graph is evaluated. Rendering, audio and storage use isolated test services.
local master,view=datasets.master,datasets.canvas
local spec=view.actor
local node,entries=spec.node,spec.objects.entryStates
local base=data[node]["azure.animator"]
local first,changes,restored,released,carried,choices=0,0,0,0,0,0
local bodies,held,withProps,posed={},{},0,0
local function find(k)return self:find(k)end
local function parameters(list)
    for _,pair in ipairs(list) do
        if pair[1]==spec.input then return pair[2] end
    end
end
function Node:set_animation_parameters(fields)
    if self.id==node then machine.patch(fields) end
end
function Node:set_animation_parameter(name,kind,value)
    if self.id==node then machine.patch({{name,value}}) end
end
function Node:play_animation_state(state,fields)
    if self.id~=node then self:set("azure.animator","state",state) return end
    assert(entries[tostring(parameters(fields))]==state)
    local actual,clip,age=machine.play(fields,state)
    assert(state==actual and clip==clipsByName[state] and age==0 and #machine.events()==0,state)
    base.state=actual
    changes=changes+1
end
function Node:take_animation_events()
    if self.id==node then return machine.events() end
    return {}
end
datasets.flow=nil
math.randomseed(41)
update(.01)
local gear=Account.gear
local hold,visibleProp=gear.hold,gear.visible
function gear.hold(on)
    held.carry=on
    hold(on)
end
function gear.visible(role,on)
    held[role]=on
    visibleProp(role,on)
end
local objectLoads=0
local function checkObject(state)
    local pose=spec.objectPoses and spec.objectPoses[state]
    if not pose then return end
    local slot=view.equipment.props[pose.role].slot
    for _,layer in ipairs(view.equipment.layers) do
        if layer.axes[1]==slot and #layer.axes==1 then
            assert(machine.surfaces(layer.parameter)==pose.index,state)
            objectLoads=objectLoads+1
            return
        end
    end
    error("Missing native visibility selector for "..state)
end
local function verifyProps(body)
    local name=spec.objects.props[tostring(body)]
    local row=name and spec.events[name]
    local joint=row and row.joint and row.joint.role
    for _,clear in ipairs(spec.clear) do
        local action=spec.events[clear]
        if action.carry~=nil then assert(held.carry==not not (row and row.carry),tostring(body))
        elseif action.joint then
            local role=action.joint.role
            assert(held[role]==(role==joint),role.." "..tostring(body))
        end
    end
    if row then carried=carried+1 end
end
local function wanted(book,profile)
    local trace=assert(profile.story("route/"..book.id))
    local motion
    for token in trace:gmatch("%d+") do
        local row=book.rows[tonumber(token)]
        local k=row.op
        if (k=="Text" or k=="VoiceText" or k=="PomodoroVoiceText" or k=="ChangeMotion")
            and row.body>=0 then motion=row.body end
    end
    return motion
end
local function run(book,path)
    local host,user,trace=nil,nil,1
    store.poses=nil
    local function boot(reset)
        machine.reset()
        base.state=machine.sample()
        user=Progress.open(self,"poses",master.economy)
        assert(not user.blocked)
        Account.actor=Actor.open(spec,find,gear,Account.audio)
        Account.actor.enter()
        gear.enter(book)
        host=Novel.perform({actor=Account.actor,audio=Account.audio,gear=gear,layout=Account.actor.layout,
            scenery=Account.scenery,archive=true,date=function()return path.stamp end,
            direction=Direction.open(self,view.novel,spec.trigger)})
        local n=changes
        local s=Novel.start(book,user,host,reset)
        if s.state.kind=="lead" then s.advance() end
        if reset then first=first+1
        else
            restored=restored+1
            local body=wanted(book,user)
            if body then
                local state=assert(entries[tostring(body)],tostring(body))
                local message=book.id.." #"..s.state.index.." expected "..state
                assert(changes==n+1 and machine.sample()==state,message.." got "..machine.sample())
                verifyProps(body)
                bodies[body]=true
                posed=posed+1
                if spec.objects.props[tostring(body)] then withProps=withProps+1 end
                base.state=machine.advance(1/60)
                checkObject(state)
                Account.actor.step(1/60,"rest",false)
                assert(base.state==state,message.." next "..base.state)
            else
                assert(changes==n)
            end
        end
        return s
    end
    local function stop()
        local n=changes
        host.stop()
        local state,clip,t=machine.sample()
        assert(changes==n+1 and state==spec.phases.rest.state and clip==clipsByName[state] and t==0)
        verifyProps(spec.phases.rest.value)
        released=released+1
    end
    local session=boot(true)
    for i=1,768 do
        local info=session.state
        if info.kind=="done" then
            assert(trace==#path.trace+1)
            stop()
            return
        elseif info.kind=="line" or info.kind=="choice" then
            stop()
            session=boot(false)
            assert(info.kind==session.state.kind and info.index==session.state.index,book.id)
            if info.kind=="choice" then
                for _=1,600 do
                    if session.state.ready then break end
                    session.tick(.25,false)
                end
                host.quiet()
                assert(session.choose(path.trace[trace]))
                trace=trace+1
                choices=choices+1
            else
                host.quiet()
                session.advance()
            end
        elseif info.kind=="wait" or info.kind=="cue" or info.kind=="lead" then
            session.advance()
        else error(book.id.." "..tostring(info.reason)) end
    end
    error("Runaway checkpoint replay "..book.id)
end
for _,test in ipairs(programs) do
    for _,path in ipairs(test.paths) do run(master.chapters[test.index],path) end
end
local count=0
for _ in pairs(bodies) do count=count+1 end
return string.format('{"books":%d,"routes":%d,"choices":%d,"restored":%d,"released":%d,"bodies":%d,'
    ..'"plays":%d,"props":%d,"posed":%d,"withProps":%d,"objectLoads":%d}',#programs,first,choices,restored,released,
    count,changes,carried,posed,withProps,objectLoads)

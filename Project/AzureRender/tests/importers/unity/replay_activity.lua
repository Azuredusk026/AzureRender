-- Exercise weighted choices, a full timer and user gestures on the published native body graph.
local view,master=datasets.canvas,datasets.master
local spec=view.actor
local desk,resumed=spec.objects and spec.objects.initial,nil
local root=data[spec.node]["azure.animator"]
local dt=1/30
local frames,beats,cups,drops,inputs,buckets,phases=0,0,0,0,0,0,0
local tracking,motion,trace,markers,voices={},nil,{},{},{}
local function find(key)return self:find(key)end
local function sample()
    local state,clip=machine.sample()
    root.state=state
    if tracking[#tracking]~=state then
        tracking[#tracking+1]=state
        trace[#trace+1]=string.format("[%d,%d]",frames,clip)
    end
end
function Node:set_animation_parameters(fields)
    if self.id~=spec.node then return end
    for _,pair in ipairs(fields) do
        if pair[1]==spec.input then
            motion=pair[2]
            inputs=inputs+1
            if resumed and not resumed[motion] then resumed[motion]=frames*dt end
        end
    end
    machine.patch(fields)
end
function Node:set_animation_parameter(key,kind,value)
    if self.id==spec.node then machine.patch({{key,value}}) end
end
function Node:play_animation_state(state,fields)
    if self.id~=spec.node then self:set("azure.animator","state",state) return end
    machine.play(fields,state)
    sample()
end
function Node:take_animation_events()
    if self.id~=spec.node then return {} end
    local batch=machine.events()
    for _,event in ipairs(batch) do
        local target=spec.cycle and spec.objects.targets[event[1]]
        if target then desk=target end
        local action=spec.events[event[1]]
        if action and action.carry~=nil then
            if action.carry then cups=cups+1 else drops=drops+1 end
        end
        beats=beats+1
    end
    return batch
end
local play=Node.try_audio_play
function Node:try_audio_play()
    if self.id==view.mixer.channels.voice then
        local asset=data[self.id]["azure.audio-source"].asset
        voices[asset]=(voices[asset] or 0)+1
    end
    return play(self)
end
local function step()
    frames=frames+1
    time=time+dt
    machine.advance(dt)
    sample()
end
local function observed(path,first,last)
    local i=1
    for j=first or 1,last or #tracking do
        if path[i]==tracking[j] then i=i+1 end
    end
    assert(i==#path+1,"Missing motion "..tostring(path[i]))
end
datasets.flow=nil
math.randomseed(78)
update(dt)
sample()
local function startTimer()
    local timer=view.timers.interval
    local previous=Dialogue.signal
    local voicesBefore={}
    function Dialogue.signal(name,id)
        local result=previous(name,id)
        if name=="begin" or name=="rest" or name=="finish" then
            assert(result and id,name)
            local row=master.chapters[id].rows[1]
            local asset=assert(master.voices[row.text])
            voicesBefore[asset]=(voicesBefore[asset] or 0)+1
            markers[#markers+1]=name
        end
        return result
    end
    timerPreset({work=1,rest=1,loops=2})
    local entered={}
    for i=1,210*30 do
        step()
        pressed=(i==1) and ("ui.click:"..timer.start) or false
        update(dt)
        local phase=timerInteraction()
        if phase~=entered[#entered] then entered[#entered+1]=phase end
    end
    Dialogue.signal=previous
    assert(table.concat(entered,",")=="tapWork,tapBreak,tapWork,tap")
    assert(table.concat(markers,",")=="begin,rest,begin,finish")
    for asset,n in pairs(voicesBefore) do assert((voices[asset] or 0)>=n,"Missing timer voice "..asset) end
    local work,rest=spec.moves.work.state,spec.moves.rest.state
    observed({work,spec.phases.work.state,rest,spec.phases.rest.state,work,spec.phases.work.state,rest})
    local user=Progress.open(self,view.account.slot,master.economy)
    local rate=master.economy.points
    local points=math.floor(math.min(120,rate.hours*3600)*rate.award/(rate.minutes*60)+1e-8)
    local day=self:local_datetime():sub(1,8)
    assert(not user.blocked and user.pending()==0 and user.level()>1 and user.points()==points)
    assert(math.abs(user.total()-120)<1e-6 and math.abs(user.work(day)-120)<1e-6)
    phases=#entered
    return user
end
local user=startTimer()
-- Resume can cross the authored work rotation threshold. Use the native desk markers
-- to select the required path, then check that the body actually entered each state.
local function resumePath(start,stop,origin,selected)
    local work,rest=spec.moves.work.state,spec.moves.rest.state
    observed({work,spec.phases.work.state,rest},1,start-1)
    local plan=spec.cycle
    if not plan then
        observed({work,spec.phases.work.state,rest},start)
        return
    end
    local function activity(mode)
        for key,target in pairs(plan.desk) do if mode==target then return key end end
        error("Unknown work layout "..tostring(mode))
    end
    local from,to=activity(origin),activity(selected)
    local changed=to~=plan.initial.work
    assert(from==plan.home)
    local request=from==to and plan.rows[to].base or plan.paths[from][to]
    local at=assert(resumed[request.value],"Missing resume command")
    if changed then assert(at>=plan.changeDelay and plan.changeChance>0,"Early work rotation") end
    local state=plan.rows[to].base.state
    if from==to then observed({state},start,stop)
    else observed({request.state,state},start,stop) end
    local destination=changed and to or plan.home
    assert(desk==plan.desk[destination],"Wrong desk after timer reset")
    if to~=destination then observed({plan.paths[to][destination].state},stop+1) end
    assert(Account.actor.phase()=="rest" or Account.actor.phase()=="invite")
end
local function elapsedTimer()
    local timer=view.timers.elapsed
    local issued,expected={},{}
    for asset,n in pairs(voices) do expected[asset]=n end
    local signal=Dialogue.signal
    function Dialogue.signal(name,id)
        local result=signal(name,id)
        if name:match("^count") then
            assert(result and id,name)
            local asset=assert(master.voices[master.chapters[id].rows[1].text])
            expected[asset]=(expected[asset] or 0)+1
            issued[#issued+1]=name
        end
        return result
    end
    local function button(key,seconds)
        for tick=1,seconds*30+1 do
            step()
            pressed=tick==1 and "ui.click:"..key or false
            update(dt)
        end
    end
    local function activeTime()
        return Account.profile.total()-user.total()
    end
    tracking={}
    if view.timers.storage then
        for _,switch in ipairs(view.switches) do
            if switch.timerMode==view.timers.storage.modes.elapsed then button(switch.trigger,0) end
        end
    end
    button(timer.start,45)
    assert(timerInteraction()=="tapWork" and math.abs(activeTime()-45)<1e-5)
    button(timer.pause,40)
    assert(timerInteraction()=="tapBreak" and math.abs(activeTime()-45)<1e-5)
    local start,origin=#tracking+1,desk
    resumed={}
    button(timer.pause,45)
    assert(timerInteraction()=="tapWork" and math.abs(activeTime()-90)<1e-5)
    local stop,selected=#tracking,desk
    button(timer.reset,25)
    assert(timerInteraction()=="tap")
    Dialogue.signal=signal
    assert(table.concat(issued,",")=="countBegin,countRest,countBegin,countFinish")
    for asset,n in pairs(expected) do assert(voices[asset] and voices[asset]>=n,"Missing count-up voice "..asset) end
    phases=phases+#issued
    for _,name in ipairs(issued) do markers[#markers+1]=name end
    resumePath(start,stop,origin,selected)
    resumed=nil
    local session=Progress.open(self,view.account.slot,master.economy)
    assert(not session.blocked and session.pending()==0 and session.points()>user.points())
    assert(math.abs(session.total()-user.total()-90)<1e-5)
    return session
end
local counted=elapsedTimer()
local function trial(key,phase,choice,probability)
    machine.reset()
    tracking,motion={},spec.phases.rest.value
    sample()
    local roll=probability or 0
    local agent=Actor.open(spec,find,Account.gear,Account.audio,function()return roll end)
    if key=="greet" or key=="finish" then agent[key]() end
    local clicked=key=="click"
    local desired=phase=="work" and "work" or "rest"
    local seen,finished=false,false
    local deadline=choice and 190 or 40
    for _=1,deadline*30 do
        step()
        Account.audio.advance(dt)
        if agent.step(dt,desired,clicked,phase=="invite") then
            assert(key=="finish" and root.state==spec.farewell.state)
            finished=true
            break
        end
        clicked=false
        if choice and motion==choice.value then seen=true roll=0 end
        if (not choice or seen) and root.state==spec.phases[phase].state and not agent.busy()
                and agent.phase()==phase then
            finished=true
            break
        end
    end
    assert(finished,key)
    if choice then
        assert(seen)
        observed(choice.path)
        buckets=buckets+1
    elseif key=="greet" then observed({spec.greeting.state,spec.phases.rest.state})
    elseif key=="click" then observed({spec.click.state,spec.phases.rest.state})
    elseif key=="finish" then observed({spec.farewell.state}) end
end
for _,key in ipairs({"greet","finish","click"}) do trial(key,"rest") end
for _,phase in ipairs({"rest","work","invite"}) do
    local plan=spec.weights[phase]
    local cutoff=1
    for _,choice in ipairs(plan.choices) do cutoff=cutoff-choice.add end
    for _,choice in ipairs(plan.choices) do
        if choice.add>0 then trial(tostring(choice.value),phase,choice,cutoff+choice.add/2) end
        cutoff=cutoff+choice.add
    end
end
assert(cups>0 and cups==drops,"Unbalanced cup events "..cups.."/"..drops)
return string.format('{"frames":%d,"events":%d,"cups":%d,"drops":%d,"motions":%d,"weighted":%d,'
    ..'"phases":%d,"voices":%d,"points":%d,"level":%d,"seconds":%.4f,'
    ..'"combinedSeconds":%.4f,"combinedPoints":%d,"trace":[%s]}',
    frames,beats,cups,drops,inputs,buckets,phases,#markers,user.points(),user.level(),user.total(),
    counted.total(),counted.points(),table.concat(trace,","))

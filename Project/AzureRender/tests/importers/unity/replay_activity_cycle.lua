-- Drive the mounted services on a native graph. Only the clock, starting candidates and draws
-- are supplied by this test. All transitions, gestures, voices and marker order come from the assets.
local view,master=datasets.canvas,datasets.master
local spec,plan=view.actor,view.actor.cycle
local root=data[spec.node]["azure.animator"]
local dt,frames,events,voices,flips,gestures,journeys=1/30,0,0,0,0,0,0
local hit,seen,history,motion,markers,played={}, {}, {},nil,{},{}
local function find(key) return self:find(key) end
local function count(t) local n=0 for _ in pairs(t) do n=n+1 end return n end
local function copy(t)
    local result={}
    for key,item in pairs(t) do result[key]=item end
    return result
end
local function sample(state)
    root.state=state
    if state~=history[#history] then
        history[#history+1]=state
        hit[state]=(hit[state] or 0)+1
    end
end
function Node:set_animation_parameters(fields)
    if self.id~=spec.node then return end
    for _,pair in ipairs(fields) do if pair[1]==spec.input then motion=pair[2] end end
    machine.patch(fields)
end
function Node:play_animation_state(state,fields)
    if self.id~=spec.node then self:set("azure.animator","state",state) return end
    machine.play(fields,state)
    sample(machine.sample())
end
function Node:take_animation_events()
    if self.id~=spec.node then return {} end
    local batch=machine.events()
    events=events+#batch
    for _,row in ipairs(batch) do markers[row[1]]=(markers[row[1]] or 0)+1 end
    return batch
end
local parameters={}
function Node:set_animation_parameter(k,t,v)
    if t=="float" then parameters[self.id.."/"..k]=v end
end
local play=Node.try_audio_play
function Node:try_audio_play()
    if self.id==view.mixer.channels.voice then voices=voices+1 end
    played[self.id]=(played[self.id] or 0)+1
    return play(self)
end
datasets.flow=nil
math.randomseed(174)
update(dt)
local profile=Account.profile
local actor,audio,gear,target,draw,pick,seq
local function start(work,rest,options)
    options=options or {}
    machine.reset()
    hit,history,markers,played,sources,motion={},{},{},{},{},nil
    sample(machine.sample())
    local rng=math.random
    local first=true
    math.random=function()
        if first then first=false return options.amount or .55 end
        return .99
    end
    audio=Mixer.open(view.mixer,master,profile,find,Account.setting)
    if options.amount==0 then assert(audio.refill()=="hot") end
    math.random=rng
    gear=Equipment.bind(view.equipment,master,profile,find)
    local input=copy(spec)
    input.cycle=copy(plan)
    if options.ordinary then input.cycle.alternating=nil end
    input.cycle.initial=copy(plan.initial)
    if work then input.cycle.initial.work=work end
    if rest then input.cycle.initial.rest=rest end
    draw,pick,seq=0,options.pick or 0,{}
    target=work and "work" or "rest"
    actor=Actor.open(input,find,gear,audio,function()return draw end)
    Account.actor,Account.gear,Account.audio=actor,gear,audio
    Dialogue.init(function()end)
    actor.activities(Dialogue.voicing,function()return table.remove(seq,1) or pick end)
    if rest then
        -- Use the normal staging and restoration path to exercise entry at a different break.
        actor.enter()
        actor.release()
    end
end
local function step(click,offer)
    frames=frames+1
    time=time+dt
    sample(machine.advance(dt))
    audio.advance(dt)
    if Dialogue.voicing() then Dialogue.step(dt,function()return false end,false,false) end
    actor.step(dt,target,click,offer)
end
local function untilState(key,seconds,condition)
    for _=1,math.ceil(seconds/dt) do
        step()
        if root.state==key and (not condition or condition()) then return end
    end
    error("Expected "..key.." at "..tostring(motion).." after "..table.concat(history," ",math.max(1,#history-6)))
end
local function path(list)
    local index=1
    for _,state in ipairs(history) do if state==list[index] then index=index+1 end end
    assert(index>#list,"Unplayed "..tostring(list[index]).." at "..tostring(motion))
end
local function stable(key)
    local base=plan.rows[key].base
    untilState(base.state,38)
    seen[key]=true
end
local function branches(key,isWork)
    local row=plan.rows[key]
    local weights=row.weights
    if not weights then return end
    for index,option in ipairs(weights.choices) do
        if option.add>0 then
            start(isWork and key,not isWork and key)
            stable(key)
            local balance,total,cut=1,0,0
            for i,unit in ipairs(weights.choices) do
                local gain=unit.start and 0 or unit.add
                if not unit.free then balance=balance-gain end
                total=total+gain
                if i<index then cut=cut+gain end
            end
            draw=(balance+cut+option.add*.5)/(balance+total)
            if option.start then draw=.999999 end
            local desired
            for _=1,(40+(option.start or 0))/dt do
                step()
                if motion==option.value then desired=option break end
                if option.other and motion==option.other.value and option.probability then desired=option.other break end
            end
            assert(desired,"Missing weighted input in "..key.." "..option.value)
            draw=0
            untilState(desired.path[#desired.path],25)
            path(desired.path)
            if option.repeatGesture then
                untilState(option.repeatGesture.path[1],option.repeatGesture.interval[2]+5)
                untilState(desired.state,15)
                flips=flips+1
            end
            local delay=option.delay or weights.interval
            untilState(row.base.state,delay[2]+26,function()return not actor.busy()end)
            gestures=gestures+1
        end
    end
end
for _,key in ipairs(plan.work) do
    start(key)
    stable(key)
    target="rest"
    stable(plan.initial.rest)
    branches(key,true)
end
for _,key in ipairs(plan.rest) do
    start(nil,key)
    stable(key)
    local item=plan.rows[key]
    if item.alternative then
        start(nil,key,{pick=.999})
        untilState(item.alternative.state,15)
    end
    branches(key,false)
end
local function wait(count)
    for _=1,math.ceil(count/dt) do step() end
end
-- Start the real timer policy with an untouched candidate pair. All desk changes must use
-- the published paths and their embedded target markers, even after the first long break.
local function otherThan(a,b)
    for _,key in ipairs(plan.work) do if key~=a and key~=b then return key end end
end
local function choose(wanted,except)
    local list={}
    for _,key in ipairs(plan.work) do if key~=except then list[#list+1]=key end end
    for i,key in ipairs(list) do if key==wanted then return (i-.5)/#list end end
    error("missing work candidate")
end
for _,origin in ipairs(plan.work) do
    for _,destination in ipairs(plan.work) do
        if origin~=destination then
            local skip=assert(otherThan(origin,destination))
            start(skip)
            target="rest"
            wait(plan.changeDelay+1)
            seq={0,choose(origin,skip)}
            target="work"
            stable(origin)
            wait(plan.changeDelay+1)
            target="rest"
            for _=1,60 do step() if actor.phase()=="rest" then break end end
            assert(actor.phase()=="rest")
            seq={0,0}
            target="work"
            stable(destination)
            local pathRow=plan.paths[origin][destination]
            path({plan.rows[origin].base.state,pathRow.state,plan.rows[destination].base.state})
            local applied=false
            for key,mode in pairs(spec.objects.targets) do
                if plan.desk[destination]==mode and markers[key] then applied=true end
            end
            assert(applied,"Missing desk event")
            journeys=journeys+1
        end
    end
end
local wakes,drinks,makers=0,0,0
local nap=plan.rows[plan.sleep]
local sleep=nap.sleep
local function asleep()
    start(nil,plan.sleep)
    stable(plan.sleep)
    untilState(sleep.asleep.state,math.ceil(100/sleep.gain)*(nap.base.duration+sleep.interval[2])+10)
    assert(actor.protected())
end
local function exitRest()
    for _=1,30*30 do
        step()
        for _,key in ipairs(plan.rest) do
            if key~=plan.sleep and plan.rows[key].base.state==root.state then
                wakes=wakes+1
                return key
            end
        end
    end
    error("No new break following sleep "..table.concat(history," ",math.max(1,#history-4)))
end
asleep()
assert(actor.touch())
local before=voices
untilState(sleep.wake.state,12)
untilState(sleep.finish.automatic or sleep.finish.state,15)
local wakeVoices=voices-before
assert(wakeVoices>0,"Wake-up was silent")
exitRest()
assert(not hit[spec.click.state] and hit[sleep.asleep.state]==1)
asleep()
for _=1,math.ceil(100/sleep.loss+1)*math.ceil(math.max(sleep.interval[2],sleep.asleep.duration)/dt) do
    step()
    if not actor.protected() then break end
end
assert(not actor.protected() and not hit[sleep.wake.state])
exitRest()
local tea=plan.rows[plan.hot]
local rule=tea.tea
local carry,point
for _,group in ipairs(view.equipment.groups) do
    if group.sites then
        carry=group
        for _,site in pairs(group.sites) do point=site end
    end
end
local function shown(nodes,mask)
    local n=0
    for _,id in ipairs(nodes) do
        if (not mask or mask[id]) and data[id]["azure.renderable"].visible then n=n+1 end
    end
    return n
end
local function arm()
    for _,layer in ipairs(view.equipment.layers) do
        local size=1
        for _,n in ipairs(layer.sizes) do size=size*n end
        local value=parameters[layer.node.."/"..layer.parameter]
        local index=math.floor((value or 0)*size)
        for j=#layer.axes,1,-1 do
            if layer.axes[j]==carry.slot then return index%layer.sizes[j] end
            index=math.floor(index/layer.sizes[j])
        end
    end
    error("Missing carried appearance controller")
end
local surfaces=0
local function placements()
    assert(carry and point)
    for i,key in ipairs(carry.keys) do
        assert(gear.preview(key))
        assert(shown(point.static)==1 and shown(point.nodes[i])==1 and arm()==0)
        assert(shown(carry.static,carry.portable)==0)
        surfaces=surfaces+1
    end
    gear.restore()
end
local function sip(options,hot,expected)
    start(nil,plan.hot,options)
    stable(plan.hot)
    if options.amount==0 then
        untilState(rule.maker.path[1],16)
        assert(not audio.hot())
        untilState(rule.maker.path[2],16)
        assert(actor.touch() and actor.protected())
        placements()
        untilState(rule.maker.path[#rule.maker.path],16)
        assert(audio.hot() and markers[rule.maker.fill]==1 and markers[rule.maker.play]==1)
        for _,key in ipairs(master.motionAudio.events[rule.maker.play].keys) do
            assert(played[view.mixer.effectNodes[key]],"Missing machine audio")
        end
        stable(plan.hot)
        path(rule.maker.path)
        makers=makers+markers[rule.maker.fill]
        assert(shown(point.static)==0 and arm()>0 and shown(carry.static,carry.portable)==0)
    end
    seq={0,0,.999,hot and 0 or .999,0,0}
    untilState(expected.path[#expected.path],42)
    untilState(tea.base.state,25)
    assert(not audio.hot())
    path(expected.path)
    drinks=drinks+1
    target="work"
    stable(plan.initial.work)
    assert(not actor.protected())
    assert(shown(point.static)==0 and arm()==0 and shown(carry.static,carry.portable)==1)
end
sip({amount=0},true,rule.hot)
sip({amount=.999},false,rule.cool)
sip({amount=.4},false,rule.warm)
local alternating=0
for _,slot in ipairs(plan.alternating or {}) do
    start(nil,plan.initial.rest)
    for i=1,2 do
        local action=slot.actions[i==1 and slot.initial or 3-slot.initial]
        actor.enter()
        actor.step(math.max(slot.first[2],plan.wait)+1,"rest",false)
        actor.release()
        seq={0,0,0}
        untilState(action.state,action.timeout)
        for _=1,math.ceil((action.duration+2)*30) do
            step()
            if root.state~=action.state and not actor.busy() then break end
        end
        assert(markers[action.event]==1 and root.state~=action.state,"Incomplete paired action")
        alternating=alternating+1
    end
end
local wild=0
for i,action in ipairs(plan.wild) do
    start(nil,plan.initial.rest,{ordinary=true})
    -- Advance only the elapsed break/interlude clocks while the story owns the graph.
    actor.enter()
    actor.step(plan.wait+1,"rest",false)
    actor.release()
    seq={0,0,0,(i-.5)/#plan.wild}
    untilState(action.state,action.timeout)
    local left=false
    for _=1,30*30 do
        step()
        if root.state~=action.state and not actor.busy() then
            for _,name in ipairs(plan.rest) do
                if root.state==plan.rows[name].base.state then left=true break end
            end
            if left then break end
        end
    end
    assert(left,"Interlude failed to return to a scheduled state")
    wild=wild+1
end
start(nil,plan.hot,{amount=.4})
stable(plan.hot)
seq={0,0,.999,0,0}
untilState(rule.warm.state,38)
untilState(rule.stretch.state,30)
untilState(tea.base.state,20)
path(rule.stretch.path)
target="work"
stable(plan.initial.work)

return string.format('{"frames":%d,"events":%d,"activities":%d,"gestures":%d,"flips":%d,"desks":%d,'
    ..'"voices":%d,"wakeVoices":%d,"wakes":%d,"maker":%d,"drinks":%d,"surfaces":%d,"interludes":%d,"alternating":%d}',
    frames,events,count(seen),gestures,flips,journeys,voices,wakeVoices,wakes,makers,drinks,surfaces,wild,alternating)

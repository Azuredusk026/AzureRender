-- Exercise full departure rules on the published body graph with deterministic lottery draws.
-- The audio test double uses each published clip's duration. No voice or progress is persisted.
local view,master=datasets.canvas,datasets.master
local spec,plan=view.actor,master.departures
local rules=spec.departures
local root=data[spec.node]["azure.animator"]
local dt,frames,events,voices,sounds,journeys,styles,gestures,restored=1/30,0,0,0,0,0,0,0,0
local plays,actual,track
local observed,variants={},{}
local function count(t)
    local n=0
    for _ in pairs(t) do n=n+1 end
    return n
end
local function find(k)return self:find(k)end
function Node:set_animation_parameters(fields)
    if self.id==spec.node then machine.patch(fields) end
end
function Node:set_animation_parameter(key,kind,value)
    if self.id==spec.node then machine.patch({{key,value}}) end
end
function Node:take_animation_events()
    if self.id~=spec.node then return {} end
    local batch=machine.events()
    events=events+#batch
    return batch
end
local play=Node.try_audio_play
function Node:try_audio_play()
    local sound=data[self.id]["azure.audio-source"].asset
    if plays then plays[self.id]=(plays[self.id] or 0)+1 end
    if self.id==view.mixer.channels.voice then actual[#actual+1]=sound end
    return play(self)
end
datasets.flow=nil
math.randomseed(174)
actual={}
update(dt)
local profile=Account.profile
local function step(agent,seconds,target)
    frames=frames+1
    time=time+seconds
    root.state=machine.advance(seconds)
    if track[#track]~=root.state then
        track[#track+1]=root.state
        assert(root.state~="")
    end
    Account.audio.advance(seconds)
    if Dialogue.voicing() then
        Dialogue.step(seconds,function()return false end,false,false)
    end
    agent.step(seconds,target,false,false)
end
local function path(states)
    local cursor=1
    for _,state in ipairs(track) do
        if state==states[cursor] then cursor=cursor+1 end
    end
    assert(cursor>#states,"Missing "..tostring(states[cursor]).." in "..table.concat(track," "))
end
local function verify(key)
    local node=assert(view.mixer.effectNodes[key])
    assert(plays[node] and plays[node]>0,"Missing audio "..key)
    sounds=sounds+1
end
local function recipe(name)
    if master.motionAudio.sequences[name] then
        for _,s in ipairs(master.motionAudio.sequences[name]) do verify(s.key) end
    else
        for _,key in ipairs(master.motionAudio.events[name].keys) do verify(key) end
    end
end
local function draw(n,len) return (n-.5)/len end
local function indexFor(choice)
    local total,value=0,nil
    for _,q in ipairs(plan.choices) do
        if profile.fullAccess or not q.requires or profile.seen(q.requires) then
            if choice==q then value=total+q.weight*.5 end
            total=total+q.weight
        end
    end
    return assert(value)/total
end
local function variety(list,index)
    local wanted=list[index].rare
    local position,count=0,0
    for i,row in ipairs(list) do
        if row.rare==wanted then
            count=count+1
            if i==index then position=count end
        end
    end
    return wanted and 0 or .999,draw(position,count)
end
local function trial(kind,family,index,emote,water)
    machine.reset()
    plays,actual,track,sources={},{},{},{}
    root.state=machine.sample()
    local rng=math.random
    math.random=function()return kind=="cold" and 0 or .999 end
    local audio=Mixer.open(view.mixer,master,profile,find,Account.setting)
    Account.audio=audio
    if kind=="cold" then assert(audio.refill()=="cold") end
    math.random=rng
    local gear=Equipment.bind(view.equipment,master,profile,find)
    local agent=Actor.open(spec,find,gear,audio,function()return 0 end)
    Account.actor,Account.gear=agent,gear
    local mode,goal="tap",nil
    local expected,draws={},{0,0}
    local function add(n) draws[#draws+1]=n end
    if kind=="cold" then add(0)
    else
        add(0)
        add(kind=="sofa" and .999 or 0)
        add(0) add(0)
    end
    local intro=journeys%#plan.voices+1
    add(draw(intro,#plan.voices))
    expected[1]=plan.voices[intro]
    add(0)
    if kind=="far" then
        add(family and 0 or .999)
        if family then
            add(indexFor(family))
            add(0)
            local info=rules.groups[family.category]
            local variants=view.equipment.props[info.role].variants
            local roll,position=variety(variants.styles,index)
            add(roll) add(position)
            local line=journeys%#family.voices+1
            add(draw(line,#family.voices))
            expected[2]=family.voices[line]
            goal=variants.styles[index]
        else add(0) add(draw(water,#plan.audio.common)) end
    elseif kind=="sofa" then
        add(0) add(0) add(0)
        local cutoff=1
        for _,row in ipairs(rules.weights.choices) do cutoff=cutoff-row.add end
        for _,row in ipairs(rules.weights.choices) do
            if row==emote then add(cutoff+row.add/2) break end
            cutoff=cutoff+row.add
        end
    end
    local ids={}
    local function speak(id)
        ids[#ids+1]=id
        assert(expected[#ids]==id,"Unexpected departure phrase "..id)
        local ok=Dialogue.signal("departure",id)
        local line=master.chapters[id].rows[1]
        assert(ok and actual[#ids]==assert(master.voices[line.text]),"Missing voice "..id)
        observed[id]=true
        voices=voices+1
        return ok
    end
    agent.departures(plan,view.equipment.props,profile,function()return mode,true end,
        Dialogue.voicing,speak,function()return plan.hours[1] end,
        function()return table.remove(draws,1) or 0 end)
    if kind=="cold" then
        for _=1,plan.interval do step(agent,1,"rest") end
    else
        mode="tapWork"
        for _=1,plan.first[1]*60 do step(agent,1,"work") end
        mode="tap"
    end
    local entered,exited,settled=agent.away(),false,false
    local shown=false
    local duration=plan.timeout*4+math.max(plan.sofa.stay[2],plan.far.stay[2])
    for _=1,math.ceil(duration/dt) do
        step(agent,dt,"rest")
        if agent.away() then entered=true
        elseif entered and not exited then
            assert(root.state==rules.base.state,"Timed out in "..root.state.." for "..kind)
            assert(not audio.waiting(plan.audio.kitchen) and not Dialogue.voicing())
            exited=true
        end
        if family then
            local role=rules.groups[family.category].role
            local current=machine.surfaces("Equipment"..view.equipment.props[role].slot)
            if current~=0 then
                shown=true
                local stride=view.equipment.props[role].variants.stride
                assert(current>goal.offset and current<=goal.offset+stride,"Prop changed style during return")
            end
        end
        if exited and root.state==spec.phases.rest.state and not agent.busy() then settled=true break end
    end
    assert(entered and settled and #draws==0,"Stalled "..kind.." "..root.state.." draws "..#draws)
    assert(#expected==#ids and #ids==#actual)
    path({rules.base.state,rules[kind].state,rules.base.state,spec.phases.rest.state})
    if family then
        local motion=rules.motions[goal.motion]
        path({motion.state,motion.wait,rules.base.state})
        assert(shown)
        recipe(plan.audio.snack)
        variants[family.category.."."..index]=true
        styles=count(variants)
    elseif emote then
        path(emote.path)
        gestures=gestures+1
    elseif water then recipe(plan.audio.common[water])
    else
        recipe(plan.audio.cold)
        assert(not audio.refill())
    end
    for _,info in pairs(rules.groups) do
        local position,visible=machine.surfaces("Equipment"..view.equipment.props[info.role].slot)
        assert(position==0 and #visible==0)
    end
    restored=restored+1
    journeys=journeys+1
end
trial("cold")
for i=1,#plan.audio.common do trial("far",nil,nil,nil,i) end
for _,choice in ipairs(plan.choices) do
    if choice.requires and not profile.fullAccess then
        assert(profile.complete(choice.requires))
        assert(Progress.open(self,view.account.slot,master.economy).seen(choice.requires))
    end
    local info=rules.groups[choice.category]
    local total=#view.equipment.props[info.role].variants.styles
    for i=1,math.max(total,#choice.voices) do trial("far",choice,(i-1)%total+1) end
    if choice.requires and profile.fullAccess then
        assert(not Progress.open(self,view.account.slot,master.economy).seen(choice.requires))
    end
end
for _,choice in ipairs(rules.weights.choices) do trial("sofa",nil,nil,choice) end
return string.format('{"frames":%d,"events":%d,"trips":%d,"styles":%d,"gestures":%d,'..
    '"voices":%d,"phrases":%d,"sounds":%d,"restored":%d}',
    frames,events,journeys,styles,gestures,voices,count(observed),sounds,restored)

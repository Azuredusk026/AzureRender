-- Use actual imported event rows with mounted mixer, equipment and actor services.
local view,master=datasets.canvas,datasets.master
local plan=master.motionAudio
local actor,graph=view.actor,view.mixer
local byKey,byNode={},{}
for _,item in ipairs(master.interaction) do byKey[item.key]=item end
for key,node in pairs(graph.effectNodes) do
    assert(not byNode[node])
    byNode[node]=key
    local src=data[node]["azure.audio-source"]
    assert(src.asset==byKey[key].asset and not src.enabled and not src.autoplay and not src.loop)
end
local current,observed={},{}
function Node:take_animation_events()
    if self.id~=actor.node then return {} end
    local result=current
    current={}
    return result
end
local count,changes,explicit,overlays,blocked,stops=0,0,0,0,0,0
local tested={}
local play=Node.try_audio_play
function Node:try_audio_play()
    local key=byNode[self.id]
    if key then
        local component=data[self.id]["azure.audio-source"]
        assert(component.asset==byKey[key].asset and not component.loop)
        assert(math.abs(component.volume-plan.levels[key]*graph.groups.interaction)<1.e-7,key)
        tested[key]=true
        observed[#observed+1]=key
    end
    return play(self)
end
datasets.flow=nil
update(.01)
local function find(key)return self:find(key)end
local gear=Account.gear
local random=math.random
local roll=.1
local function mounted(cold)
    local first=true
    math.random=function()
        if first then first=false return .999999 end
        return roll
    end
    roll=cold and 0 or .999999
    local mixer=Mixer.open(graph,master,Account.profile,find,Account.setting)
    local controller=Actor.open(actor,find,gear,mixer)
    controller.enter()
    local function emit(event)
        current={event}
        observed={}
        controller.step(.001,"rest",false)
        assert(#current==0)
        return observed
    end
    return mixer,emit
end
local function reset()
    for id in pairs(byNode) do find(id):audio_stop() end
end
local mixer,emit=mounted(true)
local byEvent={}
for _,sample in ipairs(samples) do
    local key=sample[1]
    local rule=assert(plan.events[key])
    byEvent[key]=sample
    reset()
    if rule.stop and not rule.slot then
        for _,clip in ipairs(rule.stop) do assert(mixer.effect(clip)) end
        assert(#emit(sample)==0)
        for _,clip in ipairs(rule.stop) do assert(not sources[graph.effectNodes[clip]]) end
        stops=stops+1
    elseif rule.models then
        for _,skin in ipairs(master.skins) do
            if skin.slot==rule.slot then
                assert(gear.preview(skin.key) and gear.model(rule.slot)==skin.model)
                local group=rule.models[tostring(skin.model)]
                local other=false
                for _,place in ipairs(rule.places or {}) do
                    if place==sample[7] then
                        explicit=explicit+1
                        other=group.place and place~=group.place
                    end
                end
                for i,name in ipairs(group.keys) do
                    roll=(i-.5)/#group.keys
                    reset()
                    local heard=emit(sample)
                    assert(heard[1]==(other and group.otherwise or name),key.." "..skin.key)
                    if rule.overlay then
                        assert(#heard==2 and heard[2]==plan.events[rule.overlay].keys[1])
                        overlays=overlays+1
                    else
                        assert(#heard==1 and #emit(sample)==0)
                        blocked=blocked+1
                    end
                end
                changes=changes+1
            end
        end
        gear.restore()
    elseif rule.keys then
        local issued={}
        for _=1,#rule.keys do
            reset()
            local heard=emit(sample)
            assert(#heard==1 and not issued[heard[1]],key)
            issued[heard[1]]=true
        end
        for _,clip in ipairs(rule.keys) do assert(issued[clip]) end
    else
        assert(rule.change and #emit(sample)==0)
        -- Keep each clip test independent of the previous drink or refill.
        mixer,emit=mounted(true)
    end
    count=count+1
end
reset()
mixer.advance(plan.drink.seconds)
for key,sample in pairs(byEvent) do
    local rule=plan.events[key]
    if rule.ice then assert(#emit(sample)==0)
    elseif rule.overlay then reset() assert(#emit(sample)==1) end
end
local _,filled=mounted(true)
local consume,pour,conditional
for key,sample in pairs(byEvent) do
    local rule=plan.events[key]
    if rule.change=="consume" then consume=sample end
    if rule.change=="hot" then pour=sample end
    if rule.ice then conditional=sample end
end
reset()
filled(pour)
assert(#filled(conditional)==1)
for _=1,plan.drink.full do filled(consume) end
filled(pour)
reset()
assert(#filled(conditional)==0)
local _,warm=mounted(false)
for key,sample in pairs(byEvent) do
    if plan.events[key].ice then assert(#warm(sample)==0) end
end
local sequences,steps,total=0,0,0
for name,rows in pairs(plan.sequences or {}) do
    local watch
    for key,condition in pairs(plan.predicates) do
        for _,trigger in ipairs(condition.sequences) do
            if name==trigger then watch=key end
        end
    end
    assert(watch and #rows>0)
    reset()
    local audio=mounted(false)
    observed={}
    local start=time
    assert(audio.motion(name) and audio.waiting(watch) and not audio.motion(name))
    local previous=0
    local dt=1/60
    for i,row in ipairs(rows) do
        local earliest=previous+row.delay
        while #observed<i and time-start<earliest+1 do
            assert(audio.waiting(watch))
            time=time+dt
            audio.advance(dt)
        end
        assert(observed[i]==row.key and #observed==i,name)
        local now=time-start
        assert(now+1.e-6>=earliest and now<=earliest+2.01*dt,name)
        previous=now+assert(clips[byKey[row.key].asset])
        steps=steps+1
    end
    while audio.waiting(watch) and time-start<previous+1 do
        time=time+dt
        audio.advance(dt)
    end
    assert(not audio.waiting(watch) and time-start+1.e-6>=previous and #observed==#rows)
    total=total+time-start
    sequences=sequences+1
end
math.random=random
local distinct=0
for _ in pairs(tested) do distinct=distinct+1 end
return string.format('{"events":%d,"assets":%d,"swaps":%d,"explicit":%d,"layers":%d,"blocked":%d,"stops":%d,'
    ..'"sequences":%d,"steps":%d,"elapsed":%.4f}',
    count,distinct,changes,explicit,overlays,blocked,stops,sequences,steps,total)

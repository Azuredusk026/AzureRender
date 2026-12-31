-- Stateful adapter over an imported Animator. Use its current state and clip events
-- as the clock for prop ownership, companion animators and one-shot transitions.
Actor = {}

local function ease(t,mode)
    if t>=1 then return 1 end
    if mode==2 then return 1-math.cos(math.pi*t*.5) end
    if mode==3 then return math.sin(math.pi*t*.5) end
    if mode==4 then return .5-.5*math.cos(math.pi*t) end
    if mode==5 then return t*t end
    if mode==6 then return t*(2-t) end
    if mode==7 then return t<.5 and 2*t*t or 1-2*(1-t)^2 end
    return t
end

-- Each controller moves a portion of its base weight to every eligible action.
-- Return some (or all) of a winning action's weight, retaining its cooldown.
local function selector(plan,base,random,ready,clock,store)
    local saved=plan.persistent and store[plan]
    local balance,cells=saved and saved.balance or plan.initial,saved and saved.cells or {}
    local active,previous,age,waiting=base,nil,0,0
    local function pick(bounds)
        if bounds[1]==bounds[2] then return bounds[1] end
        return bounds[1]+(bounds[2]-bounds[1])*random()
    end
    for i,row in ipairs(plan.choices) do
        if not saved then cells[i]=row.carryWeight and store[row] or 0 end
        if row.start then ready[row.value]=clock+row.start
        elseif not row.keepCooldown then ready[row.value]=nil end
    end
    local delay=plan.delayOnEnter and pick(plan.interval) or 0
    local due=clock+delay
    local function available(row,now)
        return (ready[row.value] or 0)<=now
    end
    local repeatAt
    local function variant(row,now)
        if row.repeatGesture then repeatAt=now+pick(row.repeatGesture.interval) end
        if row.alternate then
            store[row.other]=not store[row.other]
            return store[row.other] and row or row.other
        end
        if row.probability and random()>row.probability then return row.other end
        return row
    end
    local function draw(now)
        local total=balance
        for _,value in ipairs(cells) do total=total+value end
        local roll=random()*total-balance
        if roll>=0 then
            for i,row in ipairs(plan.choices) do
                roll=roll-cells[i]
                if roll<0 then
                    if not (row.unguarded or plan.persistent or available(row,now)) then break end
                    local refund=cells[i]*row.take
                    balance=balance+refund
                    cells[i]=cells[i]-refund
                    if row.delay then delay=pick(row.delay) end
                    ready[row.value]=now+pick(row.cooldown)
                    return variant(row,now)
                end
            end
        end
        local spent=0
        for i,row in ipairs(plan.choices) do
            local gain=balance*row.add
            local enabled=available(row,now)
            if enabled then cells[i]=cells[i]+gain end
            -- Stateful actions still return their debit while their timer blocks accrual.
            if not row.free and (enabled or plan.persistent) then spent=spent+gain end
        end
        balance=math.max(0,balance-spent)
        delay=pick(plan.interval)
        return base
    end
    local api={}
    local function sample(now)
        local row=draw(now)
        due=now+delay
        if plan.persistent then store[plan]={balance=balance,cells=cells} end
        for i,choice in ipairs(plan.choices) do
            if choice.carryWeight then store[choice]=cells[i] end
        end
        return row
    end
    function api.enter()
        if plan.persistent then active=sample(clock) end
        return active
    end
    function api.busy() return active~=base end
    function api.step(dt,state,now)
        if state~=previous then age=0 previous=state end
        age=age+dt
        if state~=active.state then
            waiting=waiting+dt
            if waiting<30 then return end
            active,waiting,age=base,0,0
            return base
        end
        waiting=0
        if active.repeatGesture and repeatAt<=now and now<due then
            local item=active.repeatGesture
            repeatAt=now+pick(item.interval)
            return item,active
        end
        if age+1e-6<active.duration or now<due then return end
        local row=sample(now)
        if row==active then return end
        active=row.trigger and base or row
        return row
    end
    return api
end

function Actor.open(spec,resolve,gear,audio,random)
    local api,actor={ease=ease},resolve(spec.node)
    local layout,phase="rest","rest"
    local pending,gesture,story=nil,nil,false
    local initial=(spec.gestures.rest or {})[1]
    local elapsed,nextAction,clock=0,initial and initial.delay or 0,0
    local readyAt,position,pools={},{},{}
    local cycle,blocked
    local function base()
        local activity=cycle and cycle.current(phase)
        return activity and activity.base or spec.phases[phase]
    end
    local function schedule()
        local activity=cycle and cycle.current(phase)
        local plan=spec.weights and spec.weights[phase]
        if activity and not activity.preset then plan=activity.weights end
        return plan and selector(plan,base(),random or math.random,readyAt,clock,pools)
    end
    local weights=schedule()
    local last,requestedClick=nil,false
    local gaze,curve=0,nil
    local meter=spec.mouth and audio and audio.voiceEnvelope
    local speaking,weight,peak=false,0,0
    -- The native meter already applies attack and release. Normalize per
    -- utterance with a -24 dBFS floor to avoid amplifying quiet room noise.
    local function mouth()
        if not speaking or not meter then return end
        local rms=math.min(1,math.max(0,meter()))
        peak=math.max(peak,rms)
        local nextWeight=rms/math.max(10^(-24/20),peak)
        if weight~=nextWeight then
            weight=nextWeight
            actor:set_animation_parameters({{spec.mouth,weight}})
        end
    end

    local exclusive={}
    for _,key in ipairs(spec.resetTriggers or {}) do exclusive[key]=true end
    local function signalPatch(fields,key,raised,extra)
        if key and exclusive[key] then
            for _,other in ipairs(spec.resetTriggers) do
                if other~=key and other~=extra then fields[#fields+1]={other,false} end
            end
        end
        if key then fields[#fields+1]={key,raised} end
    end
    local function trigger(row,extra)
        local fields={{spec.input,row.value}}
        signalPatch(fields,row.trigger,true,extra)
        if extra and extra~=row.trigger then fields[#fields+1]={extra,true} end
        actor:set_animation_parameters(fields)
    end
    local function lookAt(key)
        local plan=spec.weights and spec.weights[phase]
        local pair=plan and plan.looks and plan.looks[key]
        if pair then api.express(nil,pair[1],nil,pair[2]) end
    end
    local function selectPhase(name,extra,resume,restore)
        if name~=phase then lookAt("exit") end
        phase=name
        if not resume then
            if cycle then cycle.enter(phase) end
            weights=schedule()
        end
        elapsed=0
        local options=spec.gestures[phase] or {}
        if #options>0 then
            position[name]=position[name] or 1
            nextAction=options[position[name]].delay
        end
        local row=not resume and weights and weights.enter() or base()
        lookAt(tostring(row.value))
        if restore then restore(row) else trigger(row,extra) end
    end
    local function start(key,row)
        lookAt("exit")
        pending={kind=key,row=row,elapsed=0,waiting=0}
        gesture=nil
        trigger(row)
    end
    local objects=spec.objects
    local desk=objects and objects.initial
    local previous,prepareProps
    local companionPoses={}
    local function restoreCompanions()
        for id,state in pairs(companionPoses) do
            local target=resolve(id)
            if target:get("azure.animator","state")~=state then
                target:set("azure.animator","state",state)
            end
        end
        companionPoses={}
    end
    local function groupMotion(group,value,remember)
        local head=resolve(group.nodes[1])
        local values=group.fields or {{group.parameter,value}}
        local state=group.payload and value or group.state
        if state then
            for _,id in ipairs(group.nodes) do
                local target=resolve(id)
                -- A story cut may skip the return clip. Keep the pre-story pose
                -- of directly played companions once, even across several cuts.
                if remember and not companionPoses[id] then
                    local prior=target:get("azure.animator","state")
                    if prior and prior~="" then companionPoses[id]=prior end
                end
                if #values>0 and target.play_animation_state then
                    target:play_animation_state(state,values)
                else
                    target:set("azure.animator","state",state)
                    if #values>0 then target:set_animation_parameters(values) end
                end
            end
            return
        end
        if #group.nodes==1 then head:set_animation_parameters(values)
        else
            local tail={}
            for n=2,#group.nodes do tail[#tail+1]=group.nodes[n] end
            head:set_linked_animation_parameters(tail,values)
        end
    end
    local parts
    local function objectPose(state)
        local pose=spec.objectPoses and spec.objectPoses[state]
        if pose==parts then return end
        if parts and (not pose or parts.role~=pose.role) then gear.parts(parts.role,0) end
        parts=pose
        if pose then gear.parts(pose.role,pose.index) end
    end
    local function event(row)
        if api.timing and not story then api.timing.event(row) end
        local action=spec.events[row[1]]
        if not action then return end
        local payload=action.animator and action.animator.payload
        if payload and not payload[row[7]] then return end
        local value=action.parts and action.parts[row[11]]
        if value and parts and spec.objectPoses[row[11]]==parts then gear.parts(parts.role,value) end
        if action.carry~=nil then gear.hold(action.carry) end
        if action.site then gear.hold(action.site) end
        if action.joint then gear.visible(action.joint.role,action.joint.visible) end
        for _,n in ipairs(action.hidden or {}) do resolve(n):set("azure.renderable","visible",false) end
        for _,n in ipairs(action.shown or {}) do resolve(n):set("azure.renderable","visible",true) end
        if action.animator then
            groupMotion(action.animator,row[7],story and not payload)
            if cycle and not story then cycle.event(row[1],clock) end
        end
        local group=action.group
        if group then
            groupMotion(group,group.value)
            if objects then desk=objects.targets[row[1]] or desk end
        end
        if action.interaction then audio.motion(action.interaction,row[7],gear)
        elseif action.effect then audio.effect(action.effect) end
        if action.voice and not story and api.voiceCue and not api.away() then api.voiceCue(action.voice) end
    end
    local function dispatchGesture(dt)
        local list=spec.gestures[phase]
        if not list or #list==0 then return end
        elapsed=elapsed+dt
        if elapsed<nextAction then return end
        local i=position[phase] or 1
        for _=1,#list do
            local option=list[i]
            if elapsed>=option.delay and (readyAt[option.value] or 0)<=clock then break end
            i=i%#list+1
        end
        local row=list[i]
        if elapsed<row.delay or (readyAt[row.value] or 0)>clock then return end
        readyAt[row.value]=clock+row.cooldown
        position[phase]=i%#list+1
        gesture={time=0,entered=false}
        trigger(row)
    end
    local trips,interaction
    function api.activities(voicing,randomSource,achievement)
        blocked=voicing or function() return false end
        cycle=Activities.open(spec.cycle,audio,randomSource or random or math.random,blocked,achievement)
        cycle.enter(phase)
    end
    function api.protected()
        return cycle~=nil and cycle.protected() or false
    end
    function api.touch()
        if not api.protected() then return false end
        if not story and not pending and not api.away() then
            local wake=cycle.touch(actor:get("azure.animator","state"))
            if wake then trigger(wake) end
        end
        return true
    end
    function api.departures(plan,props,profile,mode,blocked,speak,hour,randomSource)
        local rng=randomSource or random or math.random
        interaction=mode
        trips=Departures.open(plan,spec.departures,{
            props=props,seen=profile.seen,fullAccess=profile.fullAccess,random=rng,audio=audio,variant=gear.variant,
            hour=hour,blocked=blocked,speak=speak,trigger=trigger,
            clear=function() objectPose(nil) end,seat=function() selectPhase(layout) end,
            face=function() api.express(0,0,false) end,
            selector=function(now)
                return selector(spec.departures.weights,spec.departures.sofa,rng,{},now,{})
            end})
    end
    function api.away() return trips~=nil and trips.active() end
    function api.step(dt,target,clicked,offer)
        mouth()
        clock=clock+dt
        if curve then
            curve.time=curve.time+dt
            local mix=math.min(curve.time/curve.duration,1)
            gaze=curve.from+(curve.target-curve.from)*ease(mix,curve.ease)
            actor:set_animation_parameters({{spec.look,gaze}})
            if mix==1 then curve=nil end
        end
        local state=actor:get("azure.animator","state")
        objectPose(state)
        for _,row in ipairs(actor:take_animation_events()) do event(row) end
        if story then return false end
        if trips then
            local mode,available=interaction()
            local ready=available and not pending and not gesture and not clicked and not requestedClick
                    and phase=="rest" and target==layout and state==base().state and not api.protected()
                    and not (weights and weights.busy()) and not (api.timing and api.timing.active())
            if trips.step(dt,state,clock,mode,ready,offer) then return false end
        end
        if api.timing and api.timing.active() then
            if pending and pending.kind=="greeting" and state==pending.row.state then pending=nil end
            if not pending then
                gesture,requestedClick=nil,false
                if api.timing.step(dt,state,trigger) then selectPhase(layout) end
                return false
            end
        end
        if clicked and not pending and not api.touch() then requestedClick=true end
        if pending then
            local task=pending
            if state==task.row.state then task.elapsed=task.elapsed+dt
            else task.waiting=task.waiting+dt end
            if task.elapsed<task.row.duration and task.waiting<(task.row.timeout or 30) then return false end
            pending=nil
            if task.kind=="farewell" then return true end
            if task.kind=="move" then layout=task.destination end
            if cycle and task.kind=="click" then cycle.clicked(clock,desk) end
            selectPhase(layout,task.row.finish)
            last=state
            return false
        end
        if gesture then
            gesture.time=gesture.time+dt
            if gesture.path then
                for _,key in ipairs(gesture.path) do
                    if state==key then gesture.entered=true break end
                end
            elseif state~=base().state then gesture.entered=true end
            local resume=gesture.resume
            local destination=resume or base()
            if not (gesture.entered and state==destination.state) and gesture.time<30 then
                return false
            end
            gesture=nil
            if resume then trigger(resume) else selectPhase(phase,nil,true) end
        end
        local desired=offer and not api.protected() and spec.phases.invite and layout=="rest" and "invite" or layout
        if cycle and (cycle.holding() or target==layout and phase==desired and not requestedClick) then
            local kind,row=cycle.step(dt,state,clock,desk,not blocked() and not (weights and weights.busy()))
            if kind then
                if kind=="motion" then trigger(row)
                elseif kind=="wild" then start("wild",row)
                elseif kind=="rotate" then selectPhase(layout) end
                return false
            end
        end
        if target~=layout then
            local move=spec.moves[target]
            if cycle then move=cycle.move(target,desk,clock) end
            if move then
                start("move",move)
                pending.destination=target
            else
                layout=target
                selectPhase(target)
            end
        elseif requestedClick then
            requestedClick=false
            start("click",spec.click)
        elseif phase~=desired then
            selectPhase(desired)
        elseif weights then
            local row,resume=weights.step(dt,state,clock)
            if row then
                if row.trigger then gesture={time=0,entered=false,path=row.path,resume=resume} end
                lookAt(tostring(row.value))
                if resume then trigger(resume,row.trigger) else trigger(row) end
            end
        elseif state==base().state then
            if state~=last then elapsed=0 end
            dispatchGesture(dt)
        end
        last=state
        return false
    end
    function api.greet()
        if not pending or pending.kind~="farewell" then
            if story then restoreCompanions() end
            story,requestedClick=false,false
            start("greeting",spec.greeting)
        end
    end
    function api.finish()
        if trips then trips.cancel() end
        if not pending or pending.kind~="farewell" then
            if story then restoreCompanions() end
            story,requestedClick=false,false
            start("farewell",spec.farewell)
        end
    end
    local function submit(fields,state)
        if state then actor:play_animation_state(state,fields)
        elseif #fields>0 then actor:set_animation_parameters(fields) end
    end
    local function expression(fields,face,look,talk,duration,mode,state)
        if face and face>=0 then fields[#fields+1]={spec.face,face} end
        if look then
            if duration and duration>0 then
                curve={from=gaze,target=look,time=0,duration=duration,
                       ease=mode and mode~=0 and mode or spec.defaultEase}
            else
                gaze,curve=look,nil
                fields[#fields+1]={spec.look,look}
            end
        end
        if talk~=nil then
            fields[#fields+1]={spec.talk,talk}
            if spec.mouth then
                speaking,peak,weight=talk,0,talk and not meter and 1.0 or 0.0
                fields[#fields+1]={spec.mouth,weight}
            end
        end
        submit(fields,state)
    end
    function api.express(face,look,talk,duration,mode)
        expression({},face,look,talk,duration,mode)
    end
    function api.motionSeconds(id)
        return (spec.motionSeconds or {})[tostring(id)]
    end
    local function clearProps()
        objectPose(nil)
        for _,name in ipairs(spec.clear or {}) do event({name}) end
        for _,node in ipairs(spec.hidden or {}) do resolve(node):set("azure.renderable","visible",false) end
    end
    local function carry(body)
        local eventName=objects.props[tostring(body)]
        if eventName then event({eventName}) end
    end
    -- The story starts and ends in a held pose. Later cues still use the graph's transitions.
    local function motion(fields,body,signal,immediate,fallback)
        local state
        if immediate then
            carry(body)
            if objects.entryStates and actor.play_animation_state then
                state=objects.entryStates[tostring(body)] or fallback
            end
            objectPose(state)
        end
        fields[#fields+1]={spec.input,body}
        local stage=spec.stage and spec.stage.trigger
        signalPatch(fields,signal,not state,state and stage)
        if state and stage and stage~=signal then fields[#fields+1]={stage,false} end
        return state
    end
    local function restore(row)
        local fields={}
        local state=motion(fields,row.value,row.trigger,true,row.state)
        submit(fields,state)
    end
    function api.layout(key)
        if not story or not objects or not objects.modes[key] then return false end
        groupMotion(objects,objects.modes[key])
        desk=key
        return true
    end
    function api.enter()
        if not spec.stage then return end
        if trips then trips.cancel() end
        lookAt("exit")
        story,pending,gesture,requestedClick=true,nil,nil,false
        previous,prepareProps=desk,objects~=nil
        clearProps()
        trigger(spec.stage)
    end
    function api.staged()
        return story and spec.stage and actor:get("azure.animator","state")==spec.stage.state
    end
    function api.pose(body,face,look,talk,duration,mode)
        if pending and pending.kind=="farewell" then return end
        story,pending,gesture,requestedClick=true,nil,nil,false
        local fields,state={}
        if body and body>=0 then
            state=motion(fields,body,(spec.triggers or {})[tostring(body)],prepareProps)
            prepareProps=false
        end
        expression(fields,face,look,talk,duration,mode,state)
    end
    function api.release()
        if not story then return end
        api.pose(nil,0,0,false)
        if previous then
            clearProps()
            if previous~=desk then api.layout(previous) end
        end
        restoreCompanions()
        local apply=previous and restore
        previous,prepareProps=nil,false
        story=false
        selectPhase(layout,nil,false,apply)
    end
    function api.cancelSpeech()
        if api.timing and api.timing.cancel() and not story then selectPhase(layout) end
    end
    function api.busy()
        return pending~=nil or gesture~=nil or story or api.away() or api.protected()
                or (api.timing~=nil and api.timing.active())
                or (weights~=nil and weights.busy())
    end
    function api.inviting()
        if phase~="invite" or pending or story then return false end
        if last==spec.phases.invite.state then return true end
        for _,row in ipairs(spec.weights.invite.choices) do
            if last==row.state then return true end
        end
        return false
    end
    function api.phase() return phase end
    return api
end

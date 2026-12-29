-- A plan may wait for a free actor. Only starting an ordinary trip spends its thresholds.
Departures = {}

function Departures.open(plan,actions,h)
    local api,random,audio,bags={},h.random,h.audio,{}
    local pending,trip
    local work,rest,elapsed,interval,previous=0,0,0,0,"tap"
    local function integer(bounds)
        local size=bounds[2]-bounds[1]+1
        return bounds[1]+math.min(size-1,math.floor(random()*size))
    end
    local function range(bounds)
        return bounds[1]+random()*(bounds[2]-bounds[1])
    end
    local function pick(rows) return rows[integer({1,#rows})] end
    local function occurs(percent) return random()*100<percent end
    local function today(pair)
        local hour=h.hour()
        return pair[(hour>=plan.hours[1] and hour<plan.hours[2]) and 2 or 1]
    end
    local workLimit,restLimit=integer(plan.first),integer(plan.rest)
    local function measure()
        local minutes=math.floor((elapsed+1e-6)/60)
        if previous=="tapWork" then work=work+minutes else rest=rest+minutes end
        elapsed=0
    end
    local function judge(dt,mode,offer)
        local finished=mode=="tap" and previous~="tap"
        if previous~=mode then
            measure()
            previous=mode
        end
        elapsed=elapsed+dt
        interval=interval+dt
        local periodic=interval+1e-6>=plan.interval
        if periodic then interval=math.max(0,interval-plan.interval) end
        if mode=="tapWork" or trip then return end
        if periodic then measure() end
        if pending=="cold" and audio.refill()~="cold" then pending=nil end
        if pending then return end
        if periodic and audio.refill()=="cold" and occurs(plan.cold) then
            pending="cold"
        elseif (periodic or finished) and (mode~="tap" or not offer)
            and (work>=workLimit or rest>=restLimit) and occurs(plan.normal) then
            pending=occurs(today(plan.kitchen)) and "far" or "sofa"
        end
    end
    local function item()
        if not occurs(today(plan.snack)) then return end
        local total,entries=0,{}
        for _,row in ipairs(plan.choices) do
            if h.fullAccess or not row.requires or h.seen(row.requires) then
                total=total+row.weight
                entries[#entries+1]=row
            end
        end
        local value=random()*total
        for _,row in ipairs(entries) do
            value=value-row.weight
            if value<0 then return row end
        end
    end
    local function style(category)
        local group=actions.groups[category]
        local rare=random()*100<=group.chance
        local matches,other={},{}
        local entries=h.props[group.role].variants.styles
        for i,row in ipairs(entries) do
            local pool=row.rare==rare and matches or other
            pool[#pool+1]=i
        end
        local index=pick(#matches>0 and matches or other)
        trip.role=group.role
        h.variant(group.role,index)
        return actions.motions[entries[index].motion]
    end
    local function speak(rows)
        local id=table.concat(rows,",")
        local bag=bags[id]
        if not bag or #bag==0 then
            bag={}
            for i,index in ipairs(rows) do bag[i]=index end
            bags[id]=bag
        end
        return h.speak(table.remove(bag,integer({1,#bag})))
    end
    local function switch(phase)
        trip.phase,trip.elapsed=phase,0
    end
    local function begin()
        if pending~="cold" then
            work,rest,elapsed=0,0,0
            workLimit,restLimit=integer(plan.work),integer(plan.rest)
        end
        trip={kind=pending,amount=0,age=0}
        pending=nil
        switch("prepare")
        h.trigger(actions.base)
    end
    local function leave(now)
        local dest=trip.kind
        trip.route=dest=="sofa" and plan.sofa or plan.far
        trip.duration=range(trip.route.stay)
        if dest=="far" then trip.item=item() end
        if dest=="sofa" then trip.selector=h.selector(now) end
        h.trigger(actions[dest])
        switch("go")
    end
    local function release(restore)
        if trip.cue and audio.waiting(plan.audio.kitchen) then audio.cancelMotion(trip.cue) end
        if trip.role then h.variant(trip.role,nil) end
        h.clear()
        trip=nil
        if restore then h.seat() end
    end
    local function seated()
        h.trigger(actions.base)
        switch("return")
    end
    local function comeback()
        if trip.kind=="cold" then audio.refill("cold") end
        if trip.item and not trip.forced then
            trip.action=style(trip.item.category)
            h.trigger(trip.action)
            switch("show")
        else seated() end
    end
    local function wait(dt,now,state)
        local sounds=plan.audio
        if trip.kind~="sofa" and not trip.cue and not trip.forced and trip.amount>=trip.due then
            trip.cue=trip.kind=="cold" and sounds.cold or trip.item and sounds.snack or pick(sounds.common)
            audio.motion(trip.cue)
        end
        if trip.amount>=(trip.forced and trip.route.force or trip.duration) then
            if trip.kind=="sofa" or not audio.waiting(sounds.kitchen) then comeback() end
        elseif trip.selector and not trip.forced then
            local row=trip.selector.step(dt,state,now)
            if row then h.trigger(row) end
        end
    end
    function api.active() return trip~=nil end
    function api.cancel()
        pending=nil
        if trip then release(false) end
    end
    function api.step(dt,state,now,mode,available,offer)
        judge(dt,mode,offer)
        if not trip then
            if not pending or not available or mode=="tapWork" or offer or h.blocked() then return false end
            begin()
            return true
        end
        local phase=trip.phase
        if mode=="tapWork" then trip.forced=true end
        trip.elapsed=trip.elapsed+dt
        if trip.last~=state then trip.last,trip.age=state,0 end
        trip.age=trip.age+dt
        if phase=="go" or phase=="stay" then trip.amount=trip.amount+dt end
        if trip.reset then
            trip.reset=trip.reset-dt
            if trip.reset<=0 then trip.reset=nil h.face() end
        end
        if phase=="prepare" then
            if trip.forced then release(true)
            elseif state==actions.base.state and not h.blocked() then
                if speak(plan.voices) then switch("announce") else release(true) end
            end
        elseif phase=="announce" then
            if trip.forced then release(true)
            elseif not h.blocked() then leave(now) end
        elseif phase=="go" then
            local target=actions[trip.kind]
            local ready=state==target.state and (trip.kind=="sofa" or
                trip.age+1e-6>=target.duration and not audio.waiting(plan.audio.walk))
            if ready or trip.forced and trip.amount>=trip.route.force then
                if trip.kind=="far" then
                    local scale=plan.audio.scale
                    trip.due=range({trip.amount*scale[1],trip.duration*scale[2]})
                else trip.due=0 end
                switch("stay")
                wait(dt,now,state)
            end
        elseif phase=="stay" then
            wait(dt,now,state)
        elseif phase=="show" then
            if trip.forced then seated()
            elseif state==trip.action.wait and not h.blocked() then
                if speak(trip.item.voices) then switch("taste") else seated() end
            end
        elseif phase=="taste" then
            if trip.forced or not h.blocked() then
                if not trip.forced then trip.reset=actions.reset end
                seated()
            end
        elseif phase=="return" and state==actions.base.state and
                (trip.forced or trip.age+1e-6>=actions.base.duration) then
            release(true)
        end
        -- Include the authored stay and any finite return path in the transition budget.
        if trip then
            local extra=trip.phase=="stay" and trip.duration or trip.phase=="return" and actions.base.duration or 0
            if trip.elapsed>plan.timeout+extra then release(true) end
        end
        return true
    end
    return api
end

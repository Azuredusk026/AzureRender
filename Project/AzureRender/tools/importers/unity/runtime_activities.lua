-- Activities share the imported Animator and the mixer's single cup with trips and voiced events.
Activities={}

local function sleep(plan,base,pick,occurs,blocked)
    local api={}
    local active,amount,age,delay,wait,hold=base,0,0,0,0,nil
    local function switch(row)
        active,age,wait=row,0,0
        return "motion",row
    end
    function api.holding() return active==plan.wake or active==plan.finish end
    function api.protected() return true end
    function api.touch(state)
        if active==plan.asleep and state==active.state then
            switch(plan.wake)
            return active
        end
    end
    function api.step(dt,state)
        if active==plan.finish and state==active.automatic then return "rotate" end
        if state~=active.state then
            wait=wait+dt
            if wait>=30 then return "rotate" end
            return "wait"
        end
        age=age+dt
        if age+1e-6<math.max(active.duration,delay) then return "wait" end
        if api.holding() then
            if blocked() and age<30 then return "wait" end
            if active==plan.finish then return "rotate" end
            hold=hold and hold+dt or 0
            if hold+1e-6>=plan.hold then return switch(plan.finish) end
        else
            age,delay=0,pick(plan.interval)
            if active==plan.asleep then
                amount=math.max(0,amount-plan.loss)
                if amount<plan.threshold and occurs(plan.probability) then return "rotate" end
            else
                amount=math.min(100,amount+plan.gain)
                if amount>=100 then return switch(plan.asleep) end
            end
        end
        return "wait"
    end
    return api
end

local function tea(plan,base,audio,pick,random,achieved)
    local api={}
    local active,age,wait,delay,entered=base,0,0,0,false
    local budget,want,ready=plan.initial,0,0
    local chance,stretch,rest=0,false,0
    local function switch(row)
        active,age,wait,entered=row,0,0,false
        return "motion",row
    end
    function api.holding() return active~=base end
    api.protected=api.holding
    function api.step(dt,state,now)
        if not active or active==plan.maker or active.trigger then
            wait=wait+dt
            if wait>=40 then return "rotate" end
            if not entered then
                for _,node in ipairs(active.path) do
                    if node==state then
                        entered=true
                        if active==plan.maker then return "motion",base end
                        break
                    end
                end
            elseif state==base.state then
                active,age=base,0
            end
            return "wait"
        end
        if state~=active.state then
            wait=wait+dt
            if wait>=30 then return "rotate" end
            return "wait"
        end
        age=age+dt
        if active==base and audio.refill()=="hot" then return switch(plan.maker) end
        if age+1e-6<math.max(active.duration,delay) then return "wait" end
        if active~=base then
            active,age,wait,entered=false,0,0,true
            return "motion",base
        end
        age=0
        if stretch then
            chance,stretch,rest=0,false,now+plan.rest
            return switch(plan.stretch)
        end
        if random()*(budget+want)<budget or ready>now or want==0 then
            local gain=now>=ready and budget*plan.add or 0
            budget,want,delay=budget-gain,want+gain,pick(plan.interval)
            return "wait"
        end
        local row=plan.warm
        if audio.hot() then
            local rate=plan.rates[achieved and achieved() and 1 or 2]
            row=random()<rate and plan.hot or plan.cool
        end
        if now>=rest then
            chance=chance+plan.increment
            stretch=random()<=chance
        end
        local amount=want*plan.take
        budget,want=budget+amount,want-amount
        ready,delay=now+pick(plan.cooldown),pick(plan.delay)
        return switch(row)
    end
    return api
end

function Activities.open(plan,audio,random,blocked,achieved)
    local api={}
    local work,rest=plan.initial.work,plan.initial.rest
    local byDesk={}
    for key,desk in pairs(plan.desk) do byDesk[desk]=key end
    local function pick(bounds)
        if bounds[2]==bounds[1] then return bounds[1] end
        return bounds[1]+(bounds[2]-bounds[1])*random()
    end
    local function occurs(chance) return random()*100<chance end
    local function pool(keys,except)
        local items={}
        for _,key in ipairs(keys) do if key~=except then items[#items+1]=key end end
        return items
    end
    local function draw(bag,all)
        if #bag==0 then for i,key in ipairs(all) do bag[i]=key end end
        return table.remove(bag,math.min(#bag,1+math.floor(random()*#bag)))
    end
    local workPool,restPool=pool(plan.work,work),pool(plan.first,rest)
    local started,limit,change,wild=0,pick(plan.seconds[rest]),plan.changeDelay,plan.wait
    local alternate={}
    for i,row in ipairs(plan.alternating or {}) do
        alternate[i]={plan=row,index=row.initial,ready=0,first=true}
    end
    -- A cancelled motion that never reached its prop event leaves both pose and timer intact.
    function api.event(name,now)
        for _,slot in ipairs(alternate) do
            local rule=slot.plan
            if rule.actions[slot.index].event==name then
                slot.ready=now+pick(slot.first and rule.first or rule["repeat"])
                slot.first,slot.index=false,3-slot.index
                return
            end
        end
    end
    local special,changed,alternative
    local phase="rest"
    local function rotate(now,desk,clicked)
        local key
        if audio.refill()=="hot" then
            key=plan.hot
            for i,item in ipairs(restPool) do if item==key then table.remove(restPool,i) break end end
        else
            for _=1,#restPool+#plan.rest do
                key=draw(restPool,plan.rest)
                if key~=rest and (key~=plan.restricted or desk==plan.requiredDesk)
                        and (key~=plan.sleep or not clicked and occurs(plan.sleepChance)) then break end
                key=nil
            end
        end
        rest=key or plan.initial.rest
        started,limit,alternative=now,pick(plan.seconds[rest]),nil
        special=nil
    end
    function api.current(name)
        if phase~=name or phase=="invite" then return end
        if name=="work" then return plan.rows[work] end
        return alternative or plan.rows[rest]
    end
    function api.enter(name)
        phase,special=name,nil
        local row=api.current(name)
        if not row then return end
        if row.alternative and not occurs(row.probability) then
            alternative={base=row.alternative}
        elseif row.sleep then special=sleep(row.sleep,row.base,pick,occurs,blocked)
        elseif row.tea then special=tea(row.tea,row.base,audio,pick,random,achieved) end
    end
    function api.move(target,desk,now)
        local origin=byDesk[desk]
        local dest
        if target=="work" then
            if now>=change and occurs(plan.changeChance) then
                work=draw(workPool,plan.work)
                change,changed=now+plan.changeDelay,true
            end
            dest=work
        else
            dest=changed and origin or plan.home
            if now-started>=limit or audio.refill()=="hot" then rotate(now,plan.desk[dest],false)
            else started=now end
        end
        phase,special=target,nil
        return origin and plan.paths[origin][dest]
    end
    function api.clicked(now,desk)
        if phase=="rest" and now-started>=plan.clickDelay and occurs(plan.clickChance) then
            rotate(now,desk,true)
            return true
        end
        return false
    end
    function api.protected() return special and special.protected() end
    function api.holding() return special and special.holding() end
    function api.touch(state) return special and special.touch and special.touch(state) or nil end
    function api.step(dt,state,now,desk,available)
        if phase~="rest" then return end
        local due=now-started>=limit
        if special and (api.holding() or not due or not available) then
            local kind,row=special.step(dt,state,now)
            if kind~="rotate" then return kind,row end
        elseif not due or not available then return end
        rotate(now,desk,false)
        local eligible
        for _,slot in ipairs(alternate) do
            if now>=slot.ready then eligible=slot break end
        end
        if (eligible or now>=wild) and occurs(plan.chance) then
            if eligible then return "wild",eligible.plan.actions[eligible.index] end
            wild=now+plan.wait
            return "wild",plan.wild[math.min(#plan.wild,1+math.floor(random()*#plan.wild))]
        end
        return "rotate"
    end
    return api
end

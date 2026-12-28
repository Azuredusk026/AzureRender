-- Rule-based visits, independent response pools and per-break scheduling.
Conversation={}

local function seconds(stamp)
    if type(stamp)~="string" or #stamp~=14 or stamp:find("%D")
        or not Progress.validDay(stamp:sub(1,8)) then return end
    local year,month=tonumber(stamp:sub(1,4)),tonumber(stamp:sub(5,6))
    local hour,minute,sec=tonumber(stamp:sub(9,10)),tonumber(stamp:sub(11,12)),tonumber(stamp:sub(13))
    if hour>=24 or minute>=60 or sec>=60 then return end
    local prev=year-1
    local count=prev*365+prev//4-prev//100+prev//400+tonumber(stamp:sub(7,8))-1
    local days={31,Progress.validDay(stamp:sub(1,4).."0229") and 29 or 28,31,30,31,30,31,31,30,31,30}
    for i=1,month-1 do count=count+days[i] end
    return count*86400+hour*3600+minute*60+sec
end

local function counter(v)
    return type(v)=="number" and v>=0 and math.tointeger(v) or 0
end

-- Match the clip and the ordinal as well as the integer payload. A marker
-- buffered before the motion request must not release the next utterance.
function Conversation.timing(plan)
    local api,task={reset=plan.reset,gaze=plan.gaze}
    function api.applies(row) return row.op==plan.command and row.body~=plan.skip end
    function api.after(row) return tonumber(row.args[2])==plan.after end
    function api.start(row,deliver)
        local track=assert(plan.tracks[tostring(row.body)])
        local code=tonumber(row.args[1])
        local marker
        if deliver and code~=0 then marker=assert(track.markers[tostring(code)]) end
        task={track=track,marker=marker,deliver=deliver,code=code,wait=0}
    end
    function api.cancel()
        local active=task and task.started
        task=nil
        return active
    end
    function api.active() return task~=nil end
    function api.event(row)
        local marker=task and task.started and task.deliver and task.marker
        if not marker or row[1]~=plan.event or row[5]~=task.code or row[11]~=marker.state
                or row[14]~=marker.clip or row[3]~=marker.ordinal or not row[13]
                or math.abs(row[13]-marker.seconds)>.0001 then return end
        local send=task.deliver
        task.deliver=nil
        send()
    end
    function api.step(dt,state,trigger)
        local track=task.track
        if not task.started then
            task.started=true
            trigger(track)
            if task.deliver and not task.marker then
                local send=task.deliver
                task.deliver=nil
                send()
            end
            return false
        end
        task.wait=task.wait+dt
        if not task.time and state==track.state then task.time=0 end
        if task.time then task.time=task.time+dt end
        if task.wait>=plan.timeout or not task.deliver and task.time and task.time>=track.duration then
            task=nil
            return true
        end
        return false
    end
    return api
end

function Conversation.motion(plan,enabled,age,random)
    if plan.cooldown and (not enabled or age<plan.cooldown) then return end
    random=random or math.random
    if plan.chance and random()*100>=plan.chance then return end
    local n=#plan.choices
    return plan.choices[n==1 and 1 or math.min(n,1+math.floor(random()*n))]
end

-- RandomList pools are consumed without replacement. The two modes share localization IDs.
function Conversation.timer(plan,books,random)
    random=random or math.random
    local bags,previous={},{}
    local function key(id) return books[id].rows[1].text end
    local function fill(pool)
        local bag=bags[pool]
        if not bag or #bag==0 then
            bag={}
            for i,id in ipairs(pool) do bag[i]=id end
            bags[pool]=bag
        end
        return bag
    end
    local function draw(rule,mode)
        local bag=fill(rule[mode])
        local n=math.min(#bag,math.floor(random()*#bag)+1)
        if #bag>1 and key(bag[n])==previous[rule] then n=n%#bag+1 end
        local id=table.remove(bag,n)
        previous[rule]=key(id)
        local peer=rule[mode=="elapsed" and "interval" or "elapsed"]
        if peer then
            local pending=fill(peer)
            for i,other in ipairs(pending) do
                if key(other)==previous[rule] then table.remove(pending,i) break end
            end
        end
        return id
    end
    local function matches(rule,v)
        local kind,limit=rule.when,rule.seconds
        if kind=="plannedMin" then return v.cycle==1 and v.planned>=limit end
        if kind=="gapMax" then return v.cycle==1 and v.gap and v.gap<=limit end
        if kind=="spanMin" then return v.span>=limit end
        if kind=="spanMax" then return v.span<=limit end
        if kind=="totalMin" then return v.total>=limit end
        if kind=="totalMax" then return v.total<=limit end
        if kind=="midway" then return v.midway end
        return kind==nil
    end
    return function(phase,mode,v)
        for _,rule in ipairs(plan[phase]) do
            if rule[mode] and matches(rule,v) and (not rule.chance or random()*100<rule.chance) then
                return draw(rule,mode)
            end
        end
    end
end

function Conversation.open(spec,profile,random)
    local api={}
    random=random or math.random
    local clock,worked,mode=0,0,nil
    local lastTalk,ready=nil,0
    local rest,delay,spoken=0,0,0
    local remaining,played={},{}
    local function chance(percent) return random()*100<percent end
    local function index(n) return math.min(n,1+math.floor(n*random())) end
    local function pool(key)
        if remaining[key] then return remaining[key] end
        local list={}
        for i,id in ipairs(spec.pools[key]) do list[i]=id end
        remaining[key]=list
        return list
    end
    local function take(list)
        return table.remove(list,index(#list))
    end
    function api.welcome(stamp,tutorial)
        local rule=spec.welcome
        local count=counter(profile.story("login/count"))+1
        local previous=profile.story("login/stamp")
        local last,now=seconds(previous),assert(seconds(stamp))
        local days=last and math.max(0,(now-last)//86400) or 0
        local touch=tutorial or not last or days>=1 or previous:sub(1,8)~=stamp:sub(1,8)
        local kind=rule.otherwise
        if tutorial then kind=rule.first
        elseif not touch then kind=rule.same
        elseif count%rule.milestone==0 then kind=rule.reward
        else
            for i,span in ipairs(rule.windows) do
                if days<=span.days then
                    kind=span.type
                    if i==1 and chance(rule.chance) then kind=rule.hours[1+now//3600%24] end
                    break
                end
            end
        end
        local key="login/last/"..kind
        local choices=rule.pools[kind]
        local lastIndex=counter(profile.story(key))
        local skip=lastIndex>=1 and lastIndex<=#choices and #choices>1
        local pick=index(#choices-(skip and 1 or 0))
        if skip and pick>=lastIndex then pick=pick+1 end
        profile.saveStory({["login/count"]=count,["login/stamp"]=stamp,[key]=pick})
        return choices[pick],touch
    end

    local function special(stamp,hour,minute)
        local day=stamp:sub(1,8)
        for i,rule in ipairs(spec.specials or {}) do
            if (rule.hour and hour==rule.hour and minute<=rule.untilMinute)
                or (rule.min and worked>=rule.min and worked<rule.max) then
                local today=played[i]
                if not today or today.day~=day then
                    today={day=day}
                    for n,v in ipairs(rule.pool) do today[n]=v end
                    played[i]=today
                end
                if #today>0 and chance(rule.chance) then
                    local pick=take(today)
                    if rule.min then played[i]={day=day} end
                    return pick
                end
            end
        end
    end
    function api.reaction(name,stamp)
        if name=="exit" then
            for _,row in ipairs(spec.exit or {}) do
                if clock>=(row.min or 0) and clock<=(row.max or math.huge) and chance(row.chance) then
                    if #pool(row.type)==0 then remaining[row.type]=nil end
                    return take(pool(row.type))
                end
            end
        end
        local rule=spec.reactions[name]
        if not rule then return end
        local hour=tonumber(stamp:sub(9,10))
        if name=="idle" then
            local timed=special(stamp,hour,tonumber(stamp:sub(11,12)))
            if timed then return timed end
        end
        local base,extra=rule.default,rule.hours[hour+1]
        if #pool(base)==0 and #pool(extra)==0 then
            remaining[base],remaining[extra]=nil,nil
        end
        if #pool(base)==0 or (#pool(extra)>0 and chance(rule.chance)) then return take(pool(extra)) end
        return take(pool(base))
    end
    function api.restart()
        delay=clock+spec.idle.lo+random()*(spec.idle.hi-spec.idle.lo)
    end
    function api.step(dt,phase,available,emit)
        if mode~=phase then
            mode,rest,spoken=phase,clock,0
            api.restart()
        end
        clock=clock+dt
        if phase=="work" then worked=worked+dt return end
        local idle=spec.idle
        if available and spoken<idle.limit and clock-rest>=idle.reset and clock>=delay
                and chance(idle.chance) and emit() then
            spoken=spoken+1
            api.restart()
        end
    end
    local expires,probability=0,0
    function api.offer(duration)
        local rule=spec.choice
        expires=clock+rule.seconds
        probability=rule.maximum*math.min(1,math.max(0,duration)/rule.ramp)
    end
    function api.reflect() return clock<expires and random()<probability end
    function api.accept() expires=0 end
    function api.interlude(books,allowed)
        if clock<ready then return end
        local roll,unseen,old=random()*100,{},{}
        for _,book in ipairs(books) do
            if book.id~=lastTalk and allowed(book) then
                local seen=profile.seen(book.id)
                local threshold=tonumber(book.args[seen and 2 or 1])
                if threshold and threshold>0 and threshold>=roll then
                    local target=seen and old or unseen
                    target[#target+1]=book
                end
            end
        end
        if #unseen>0 then return take(unseen) end
        if #old>0 then return take(old) end
    end
    function api.started(book)
        ready,lastTalk=clock+spec.interval,book.id
    end
    return api
end

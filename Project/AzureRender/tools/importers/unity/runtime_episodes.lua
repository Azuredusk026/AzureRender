-- Serial chapter eligibility is a projection of committed history, including older saves.
Episodes = {}

-- Capture the scene's first eligible event once per room activation. The scheduled
-- countdown follows the wall clock independently of login bonuses and the timer.
local function calendar(master,profile,episodes,clock)
    local plan=master.episodes.calendar
    local date=plan.anniversary
    local timer=plan.countdown
    local field="profile/birthday"
    local api,byId={},{}
    local selected
    local function nextChapter()
        local _,i=episodes.next()
        return i or #master.episodes.main+1
    end
    local function valid(key)
        return type(key)=="string" and #key==4 and Progress.validDay(date.reference..key)
    end
    function api.birthday()
        local saved=profile.get(field)
        if valid(saved) then return saved end
    end
    function api.valid(month,day)
        if type(month)~="number" or type(day)~="number"
                or month<1 or month>12 or day<1 or day>31 or not math.tointeger(month)
                or not math.tointeger(day) then return false end
        return valid(string.format("%02d%02d",month,day))
    end
    function api.register(month,day)
        if api.birthday() or not api.valid(month,day) then return false end
        return profile.preference(field,string.format("%02d%02d",month,day))
    end
    local function matches(rule,stamp)
        if rule.period then return stamp>=rule.period[1] and stamp<rule.period[2] end
        local expected=api.birthday()
        if expected==date.leap and not Progress.validDay(stamp:sub(1,4)..date.leap) then
            expected=date.fallback
        end
        return expected==stamp:sub(5,8)
    end
    local login=profile.story("login/stamp")
    local now=clock():sub(1,8)
    local returning=type(login)=="string" and #login==14 and Progress.validDay(login:sub(1,8))
            and profile.seen(plan.tutorial) and Progress.validDay(now)
    local nextIndex=nextChapter()
    for _,rule in ipairs(plan.ordered) do
        byId[master.chapters[rule.index].id]=rule
        if not selected and returning and nextIndex~=rule.exclude and nextIndex>rule.after
                and matches(rule,now) then selected=rule end
    end
    function api.active() return selected end
    function api.offer(mode)
        if not selected or selected.mode~=mode or nextChapter()==selected.exclude then return end
        local book=master.chapters[selected.index]
        if not profile.seen(book.id) then return book end
    end
    local armed,played=false,false
    local scheduled=master.chapters[timer.index]
    function api.allowed(book)
        local rule=byId[book.id]
        if book.id==scheduled.id then
            local stamp=clock()
            return played and stamp>=timer.begin and stamp<timer["end"],"period"
        end
        if rule and (rule~=selected or nextChapter()==rule.exclude) then return false,"period" end
        return true
    end
    function api.disarm() armed=false end
    function api.tick(ready)
        if played then return end
        local stamp=clock()
        if stamp<timer.arm or stamp>=timer["end"] then
            if armed then armed=false return "cancel" end
            return
        end
        if not armed then armed=true return "arm" end
        if stamp<timer.begin or not ready then return "wait" end
        played,armed=true,false
        return "play",scheduled
    end
    return api
end

function Episodes.open(master, profile, clock)
    local plan=master.episodes
    local gate,outfit=plan.gate,plan.layout
    local ordered,positions,api={},{},{}
    local earned="episode/earned"
    local work="episode/work"
    local costume="episode/appearance"
    for i,index in ipairs(plan.main) do
        local book=master.chapters[index]
        ordered[i],positions[book.id]=book,i
    end
    function api.next()
        for i,book in ipairs(ordered) do
            if not profile.seen(book.id) then return book,i end
        end
    end
    function api.allowed(book)
        local position=positions[book.id]
        if profile.seen(book.id) then return true end
        if api.calendar then
            local ok,why=api.calendar.allowed(book)
            if not ok then return false,why end
        end
        if api.special then
            local ok,why,required=api.special.allowed(book,position)
            if not ok then return false,why,required end
        end
        if not position then return true end
        local first,i=api.next()
        if i~=position then return false,"order",first end
        if position==gate.episode and profile.story(earned)~=true then return false,"session" end
        return true
    end
    function api.settle(target,result)
        local _,i=api.next()
        if not i or i>gate.episode or profile.level()<gate.level or profile.story(earned)==true then return end
        local prior=tonumber(profile.story(work)) or 0
        local seconds=math.min(gate.accumulated,math.max(0,prior)+profile.pending())
        local complete=result=="interval" or (result=="elapsed" and profile.pending()+1e-8>=gate.countup)
        target[work]=seconds
        if seconds+1e-8>=gate.accumulated or (i==gate.episode and complete) then target[earned]=true end
    end
    function api.reconnect()
        return profile.story(earned)==true and profile.level()>=gate.level
    end
    function api.remaining()
        return math.max(0,gate.accumulated-math.max(0,tonumber(profile.story(work)) or 0))
    end
    function api.checkpoint(target,id,complete)
        if complete and api.special then api.special.complete(target,id) end
        local choice=outfit.choices[id]
        if choice and not profile.seen(outfit.unlock) and not profile.seen(id) then
            local nextBook=api.next()
            if nextBook and nextBook.id==id then target[costume]=choice end
        end
    end
    function api.outfit(slot)
        if slot~=outfit.slot or profile.selected(slot)~=nil then return end
        local key=profile.story(costume)
        if key then
            for _,choice in pairs(outfit.choices) do if key==choice then return key end end
        end
    end
    if plan.series then api.special=Special.open(master,profile,api,clock) end
    if plan.calendar and clock then api.calendar=calendar(master,profile,api,clock) end
    function api.offer()
        if api.special then return api.special.offer() end
        return api.next()
    end
    return api
end

-- Serial chapter eligibility is a projection of committed history, including older saves.
Episodes = {}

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
    function api.offer()
        if api.special then return api.special.offer() end
        return api.next()
    end
    return api
end

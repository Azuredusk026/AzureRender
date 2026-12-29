-- Only the selected series receives experience. Time and spendable points stay global.
Special = {}

function Special.open(master,profile,sequence,clock)
    local plan,cap=master.episodes,master.episodes.cap
    local byKey,byChapter,api={},{},{}
    local current="series/selected"
    for _,group in ipairs(plan.series) do
        byKey[group.key]=group
        for _,index in ipairs(group.chapters) do byChapter[master.chapters[index].id]=group end
    end
    local function finished()
        local _,pos=sequence.next()
        return pos and pos-1 or #plan.main
    end
    local function waiting(group)
        for i,index in ipairs(group.chapters) do
            local book=master.chapters[index]
            if not profile.seen(book.id) then return book,i end
        end
    end
    function api.reason(group)
        if not waiting(group) then return "read" end
        if profile.fullAccess then return end
        if group.period[1] then
            local now=clock()
            if now<group.period[1] or now>group.period[2] then return "period" end
        end
        local pos=finished()
        if pos<group.unlock then return "order",master.chapters[plan.main[group.unlock]] end
        if pos>=cap.pause and pos<cap.resume then return "order",master.chapters[plan.main[cap.resume]] end
    end
    function api.active()
        local group=byKey[profile.story(current)]
        if group and not api.reason(group) and (not group.optIn or profile.story("series/enable/"..group.key)) then
            return group
        end
    end
    function api.toggle(group)
        if byKey[group.key]~=group then return false,"unknown" end
        local why,required=api.reason(group)
        if why then return false,why,required end
        local on=api.active()~=group
        local changes={[current]=on and group.key or ""}
        if group.optIn then changes["series/enable/"..group.key]=on end
        if not profile.saveStory(changes) then return false,"failure" end
        return true,on
    end
    function api.progress(group)
        local value=tonumber(profile.story("series/xp/"..group.key)) or 0
        local level=1
        for _,cost in ipairs(group.thresholds) do
            if value+1e-8<cost then return level,math.max(value,0),cost end
            value=math.max(0,value-cost)
            level=level+1
        end
        return level,0,0
    end
    function api.offer()
        local group=api.active()
        if group then return waiting(group) end
        return sequence.next()
    end
    function api.allowed(book,main)
        local group=byChapter[book.id]
        if not group then
            if main and api.active() then return false,"mode" end
            return true
        end
        local why,required=api.reason(group)
        if why then return false,why,required end
        local first,i=waiting(group)
        if first~=book then return false,"order",first end
        if api.active()~=group then return false,"mode" end
        if api.progress(group)<group.levels[i] then return false,"work",group end
        return true
    end
    function api.complete(target,id)
        local group=byKey[profile.story(current)]
        if not group then return end
        local pause=master.chapters[plan.main[cap.pause]]
        local last=master.chapters[group.chapters[#group.chapters]]
        if id==pause.id and not profile.seen(id) or id==last.id then target[current]="" end
    end
    function api.award(target,xp)
        local group=api.active()
        if group then
            local field="series/xp/"..group.key
            local _,value,cost=api.progress(group)
            local earned=math.min(xp,math.max(0,cost-value))
            target[field]=math.max(0,tonumber(profile.story(field)) or 0)+earned
            return 0
        end
        if finished()<cap.untilEpisode then
            local budget=-profile.xp()
            for i=profile.level(),cap.maximum-1 do
                budget=budget+(master.economy.thresholds[i] or master.economy.after)
            end
            xp=math.min(xp,math.max(budget,0))
        end
        return xp
    end
    return api
end

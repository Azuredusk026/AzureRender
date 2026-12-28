-- Real chapter order and outfit layout with a fresh owner on every restart.
local storage={}
function storage:read_save() return self.payload end
function storage:try_write_save(_,v) self.payload=v return true end
local now="20261226080000"
local function load()
    local p=Progress.open(storage,"test",master.economy)
    assert(not p.blocked)
    p.episodes=Episodes.open(master,p,function()return now end)
    return p
end
local day=0
local function session(target,dt,mode)
    local date=string.format("2026%02d%02d",day//28+1,day%28+1)
    day=day+1
    assert(target.tick(date,dt) and target.settle(mode))
    return load()
end
local function checkRoom(profile,i,canStart)
    local layers,filters={},nil
    local player={}
    function player:set(name,key,value) layers[name.."."..key]=value end
    local services={profile=profile,audio={filter=function(values)filters=values end}}
    local effects=Direction.room(player,room,services)
    effects.resume()
    assert(effects.disconnected()==(i==room.lost))
    assert((not not filters)==(i==room.warning or i==room.lost))
    if filters then assert(filters.ambient and filters.system and filters.interaction) end
    if i==room.warning then
        assert(layers["azure.screen-noise.opacity"]==room.opacity)
        assert(layers["azure.screen-chromatic.unstable"]==room.unstable)
    elseif i==room.lost and room.signal then
        local key="azure.screen-signal.ratio"
        assert(layers[key]==room.signal.start and room.signal.start>0 and room.signal.stop==0)
        for name in pairs(layers) do assert(name==key) end
    else assert(not next(layers)) end
    local book=profile.episodes.next()
    if canStart then assert(book and effects.ready(false)==book) else assert(not effects.ready(false)) end
    if not book then return end
    effects.pause(book)
    assert(not filters and not effects.disconnected())
    for _,value in pairs(layers)do assert(value==0)end
    effects.resume()
    assert(not effects.ready(false))
    if i==room.lost and room.signal then assert(layers["azure.screen-signal.ratio"]==room.signal.start) end
    if canStart then assert(effects.ready(true)==book) end
end
local cfg=master.episodes
local p=load()
local finished,skipped,outfits,seen,progress=0,0,0,0,0
local function resolve()
    return {set=function()end,set_animation_parameter=function()end}
end
local function play(book)
    local slot=cfg.layout.slot
    local equip=Equipment.bind(gear,master,p,resolve)
    local expect=cfg.layout.choices[book.id]
    local function start(profile,reset)
        local h=Novel.perform({actor={pose=function()end,release=function()end},gear=equip,
            date=function()return now end,
            audio={say=function()return true end,stop=function()end,scene=function()end,
                   score=function()end,scoreVolume=function()end,sound=function()end}})
        return Novel.start(book,profile,h,reset),h
    end
    local instance,host=start(p,true)
    for step=1,1024 do
        local info=instance.state
        if info.kind=="done" then
            host.stop()
            assert(p.seen(book.id) and not p.story("route/"..book.id))
            p=load()
            local fresh=Equipment.bind(gear,master,p,resolve)
            if expect then
                assert(equip.active(slot)==expect and fresh.active(slot)==expect,book.id)
                outfits=outfits+1
            end
            return
        end
        if info.kind=="line" or info.kind=="choice" then
            host.stop()
            p=load()
            equip=Equipment.bind(gear,master,p,resolve)
            if expect then assert(equip.active(slot)==expect,book.id) end
            instance,host=start(p,false)
            assert(instance.state.kind==info.kind and instance.state.index==info.index)
            progress=progress+1
        end
        if info.kind=="choice" then
            if not instance.state.ready then
                for _=1,600 do
                    instance.tick(.25,false)
                    if instance.state.ready then break end
                end
            end
            assert(instance.choose(1),book.id)
        else
            assert(info.kind~="error",book.id)
            instance.advance()
        end
    end
    error("chapter did not finish "..book.id)
end
-- Run all order checks again with a high-level account to isolate chapter restrictions.
local initial=storage.payload
local last=master.chapters[cfg.main[#cfg.main]]
for _=1,30 do
    if p.level()>=last.level then break end
    -- Simulate a pre-sequence save. Current saves cap XP until the qualifying episode.
    p.episodes=nil
    p=session(p,master.economy.xp.hours*3600,"skipped")
end
assert(p.level()>=last.level)
local blocked=0
for i,index in ipairs(cfg.main) do
    local book=master.chapters[index]
    for j=i+1,#cfg.main do
        local allowed,why,required=Novel.allowed(master.chapters[cfg.main[j]],p,{})
        assert(not allowed and why=="order" and required==book)
        blocked=blocked+1
    end
    if i==cfg.gate.episode and not Novel.allowed(book,p,{}) then
        local _,why=Novel.allowed(book,p,{})
        assert(why=="session")
        p=session(p,cfg.gate.countup,"elapsed")
    end
    assert(Novel.allowed(book,p,{}) and p.complete(book.id,{}),book.id)
end
storage.payload=initial
p=load()
for i,index in ipairs(cfg.main) do
    local book=master.chapters[index]
    assert(book==p.episodes.next())
    checkRoom(p,i,false)
    while p.level()<book.level do
        assert(not Novel.allowed(book,p,{}))
        local xp=master.economy.xp
        local dt=(p.nextLevel()-p.xp())*60*xp.minutes/xp.award
        local before=p.level()
        p=session(p,dt,"interval")
        assert(p.level()>before)
    end
    if i==cfg.gate.episode then
        assert(not Novel.allowed(book,p,{}))
        local snapshot=storage.payload
        local delta=cfg.gate.countup
        p=session(p,delta-1,"elapsed")
        checkRoom(p,i,false)
        assert(not Novel.allowed(book,p,{}))
        p=session(p,cfg.gate.accumulated-delta,"skipped")
        assert(not Novel.allowed(book,p,{}) and p.episodes.remaining()==1)
        p=session(p,1,"skipped")
        assert(Novel.allowed(book,p,{}))
        checkRoom(p,i,true)
        storage.payload=snapshot
        p=session(load(),delta,"elapsed")
        assert(Novel.allowed(book,p,{}))
        checkRoom(p,i,true)
        storage.payload=snapshot
        p=session(load(),60,"interval")
        checkRoom(p,i,true)
    end
    assert(Novel.allowed(book,p,{}),book.id)
    for j,other in ipairs(cfg.main) do
        if i<j then assert(not Novel.allowed(master.chapters[other],p,{})) skipped=skipped+1 end
        if i>j then assert(Novel.allowed(master.chapters[other],p,{})) seen=seen+1 end
    end
    play(book)
    finished=finished+1
end
assert(not p.episodes.next() and blocked==skipped)
checkRoom(p,nil,false)
local mainProgress=progress
local special,rewards,periods=0,0,0
local baseline,bank=p.level(),p.xp()
for _,group in ipairs(cfg.series or {}) do
    if group.period[1] then
        now="20000101000000"
        assert(not p.episodes.special.toggle(group))
        now=group.period[2]
        assert(p.episodes.special.toggle(group))
        now="20991231235959"
        assert(not p.episodes.special.active())
        now=group.period[1]
        assert(p.episodes.special.toggle(group) and not p.episodes.special.active())
        periods=periods+1
    end
    local mode=p.episodes.special
    assert(mode.toggle(group))
    p=load()
    assert(p.episodes.special.active()==group)
    for i,index in ipairs(group.chapters) do
        local book=master.chapters[index]
        assert(book==p.episodes.offer())
        local n,value,cost=p.episodes.special.progress(group)
        if n<group.levels[i] then
            local open,why=Novel.allowed(book,p,{})
            assert(not open and why=="work" and value==0)
            local dt=cost*60*master.economy.xp.minutes/master.economy.xp.award
            p=session(p,dt-1,"interval")
            assert(not Novel.allowed(book,p,{}))
            p=session(p,1,"interval")
            assert(p.episodes.special.progress(group)==n+1)
        end
        assert(Novel.allowed(book,p,{}) and p.level()==baseline and p.xp()==bank)
        play(book)
        for _,kind in ipairs({"skins","environments"}) do
            for _,item in ipairs(master[kind]) do
                if item.access.chapter==book.id then
                    assert(p.permitted(kind,item))
                    rewards=rewards+1
                end
            end
        end
        special=special+1
    end
    assert(not p.episodes.special.active() and not p.episodes.special.toggle(group))
    now="20991231235959"
    for _,index in ipairs(group.chapters) do assert(Novel.allowed(master.chapters[index],p,{})) end
end
return string.format('{"finished":%d,"skipped":%d,"highLevel":%d,"outfits":%d,"replays":%d,"resumed":%d,"level":%d,'
    ..'"special":%d,"specialResumed":%d,"rewards":%d,"periods":%d}',
    finished,skipped,blocked,outfits,seen,mainProgress,p.level(),special,progress-mainProgress,rewards,periods)

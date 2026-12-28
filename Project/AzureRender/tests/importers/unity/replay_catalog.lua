-- Run by catalog_evidence.py with read-only data from the mounted tables.
local store,blocked,nodes,elapsed,markers={},false,{},0,{}
local profile,gear,mixer,scene
local sky,light=view.skyViews,view.lighting
local stats={windows=0,periods=0,overlays=0,restoredViews=0,storyCues=0,storyGroups=#stories,
    sounds=0,markers=0,models=0,slots=0,skins=0,removed=0,restoredSkins=0,storyLocks=0,
    purchases=0,debited=0,rollbacks=0}
function store:read_save() return self.payload end
function store:try_write_save(_,v)
    if blocked then return false end
    self.payload=v
    return true
end
local events={}
for _,clip in ipairs(master.events) do events[clip.asset]=clip end
local function find(id)
    assert(components[id],"Scene has no node "..id)
    if nodes[id] then return nodes[id] end
    local n={}
    function n:set(kind,field,value)
        assert(components[id][kind],id.." missing "..kind)
        self[field]=value
    end
    function n:set_animation_parameter(key,kind,value)
        assert(components[id]["azure.animator"] and kind=="float" and value>=0 and value<=1,id)
        self[key]=value
    end
    function n:audio_stop() self.playing=false end
    function n:audio_playing() return self.playing and (not self.expires or elapsed<self.expires-1.e-8) end
    function n:try_audio_play()
        assert(self.asset and self.enabled and self.volume>=0)
        local clip=events[self.asset]
        if clip then
            markers[#markers+1]=clip.key
            self.expires=elapsed+clip.seconds
        end
        self.playing=true
        return true
    end
    nodes[id]=n
    return n
end
local function restart()
    nodes={}
    profile=Progress.open(store,"isolated",master.economy)
    assert(not profile.blocked)
    gear=Equipment.bind(view.equipment,master,profile,find)
    mixer=Mixer.open(view.mixer,master,profile,find,function()return 50 end)
    scene=Scenery.open(view,master,profile,mixer,find,function()end)
end
local function selector(period,key)
    assert(find(light.selector).index==light.targets[view.scenery.periods[period]].index,period)
    assert(find(sky.selector).index==sky.targets[key or period],key or period)
    for id,palette in pairs(view.scenery.periodSurfaces or {}) do
        for name,surface in pairs(palette) do
            assert((find(surface.id).visible==true)==(id==(key or period) and name==view.scenery.periods[period]))
        end
    end
end
restart()
local periods,overlays,sounds,byKey={},{},{},{}
local budget=0
for _,row in ipairs(master.environments)do
    byKey[row.key]=row
    if row.window then
        stats.windows=stats.windows+1
        local list=view.scenery.periods[row.key] and periods or overlays
        list[#list+1]=row
    end
    if row.loop then sounds[#sounds+1]=row end
    if row.access.kind~="free" then
        assert(not profile.permitted("environments",row))
        if row.loop then assert(not scene.sound(row)) end
        if view.scenery.periods[row.key] then assert(not scene.period(view.scenery.periods[row.key]))
        else assert(not scene.select(row,true)) end
    end
    budget=budget+(row.access.price or 0)
end
for _,skin in ipairs(master.skins)do
    if skin.access.kind~="free" then assert(not gear.equip(skin)) end
    budget=budget+(skin.access.price or 0)
end
assert(not store.payload)
local rate=master.economy.points
for day=1,1024 do
    if profile.points()>=budget then break end
    local date=string.format("%04d%02d%02d",2000+(day-1)//336,1+(day-1)//28%12,1+(day-1)%28)
    assert(profile.tick(date,math.min(24,rate.hours)*3600) and profile.settle())
end
local funds=profile.points()
assert(funds>=budget)
local function unlock(bucket,item)
    local rule=item.access
    if rule.kind=="story" then
        if not profile.seen(rule.chapter) then assert(profile.complete(rule.chapter)) end
        stats.storyLocks=stats.storyLocks+1
    elseif rule.kind=="purchase" then
        local before=profile.points()
        blocked=true
        if bucket=="environments" then
            assert(not scene.select(item,true,true) and not scene.audible(item) and not scene.current())
        else assert(not gear.equip(item,true)) end
        blocked=false
        assert(not profile.permitted(bucket,item) and profile.points()==before)
        stats.rollbacks=stats.rollbacks+1
        if bucket=="environments" then
            assert(scene.select(item,true,true) and scene.current()==item.key)
            assert(not scene.select(item,true,true))
            assert(scene.select(item,true) and not scene.current())
        else
            local rev=store.payload[2]
            assert(gear.equip(item,true) and profile.selected(item.slot)==item.key and store.payload[2]==rev+1)
        end
        assert(profile.purchase(bucket,item) and profile.points()==before-rule.price)
        stats.purchases=stats.purchases+1
        stats.debited=stats.debited+rule.price
    end
    assert(profile.permitted(bucket,item))
end
for _,row in ipairs(master.environments)do unlock("environments",row) end
for _,period in ipairs(periods)do
    local k=period.key
    assert(scene.period(view.scenery.periods[k]) and scene.time()==k)
    selector(k)
    stats.periods=stats.periods+1
    for _,row in ipairs(overlays)do
        assert(scene.select(row,false) and scene.current()==row.key and not scene.audible(row))
        selector(k,row.key)
        restart()
        selector(k,row.key)
        assert(scene.time()==k and scene.current()==row.key)
        stats.restoredViews=stats.restoredViews+1
        assert(scene.select(row,false) and not scene.current())
        selector(k)
    end
end
stats.overlays=#overlays
for _,row in ipairs(overlays)do
    if row.loop or row.sequence then
        assert(scene.select(row,true) and scene.audible(row))
        assert(scene.select(row,false) and scene.audible(row) and not scene.current())
        assert(scene.sound(row) and not scene.audible(row))
    end
end
for i,row in ipairs(sounds)do
    assert(scene.sound(row) and scene.level(row,i*17%101))
    assert(not scene.current())
end
restart()
for i,row in ipairs(sounds)do
    local n=find(view.mixer.loops[row.loop])
    assert(n.loop and n:audio_playing() and scene.audible(row))
    assert(scene.level(row)==i*17%101 and math.abs(n.volume-view.mixer.groups.ambient*(i*17%101)/100)<1.e-8)
    assert(scene.sound(row) and not n:audio_playing())
    stats.sounds=stats.sounds+1
end
assert(stats.sounds==#master.loops)
for key,sequence in pairs(view.scenery.sequences) do
    local row=byKey[key]
    assert(scene.select(row,true))
    markers={}
    local frames=math.ceil(sequence.duration*60)
    for i=1,frames*2 do
        elapsed=elapsed+sequence.duration/frames
        scene.step(sequence.duration/frames)
        local track=(view.scenery.particleClocks or {})[key]
        if track then assert(math.abs(find(track.node).Phase-i%frames/frames)<1.e-7) end
    end
    assert(#markers==#sequence.marks*2)
    for i,name in ipairs(markers)do assert(name==sequence.marks[1+(i-1)%#sequence.marks][2])end
    stats.markers=stats.markers+#markers
    assert(scene.select(row,true) and not scene.audible(row))
end
local original=scene.time()
assert(scene.select(overlays[1],false))
for _,cues in ipairs(stories)do
    local period,overlay=original,nil
    local saved=store.payload
    for _,item in ipairs(cues)do
        local key,enabled=item[1],tonumber(item[2])==1
        assert(scene.preview(key,enabled))
        if view.scenery.periods[key] then period=enabled and key or original
        elseif enabled then overlay=key
        elseif overlay==key then overlay=nil end
        selector(period,overlay)
        stats.storyCues=stats.storyCues+1
    end
    scene.restore()
    selector(original,overlays[1].key)
    assert(store.payload==saved)
end
local groups,models,props={},{},{}
for _,g in ipairs(view.equipment.groups)do
    assert(not groups[g.slot])
    groups[g.slot]=g
    stats.slots=stats.slots+1
end
for _,v in pairs(view.equipment.props or {}) do props[v.slot]=v.initial end
for _,model in ipairs(master.models)do
    assert(groups[model.slot] and not models[model.id])
    models[model.id]=model.slot
    stats.models=stats.models+1
end
local function position(group)
    local active=gear.active(group.slot)
    if active=="" then assert(group.optional) return 0 end
    for i,key in ipairs(group.keys)do if key==active then return i end end
    error(active)
end
local function verifyOutfit(held)
    for _,g in pairs(groups) do
        local chosen={}
        for _,key in ipairs(g.nodes[position(g)] or {})do chosen[key]=true end
        for _,key in ipairs(g.static)do
            local visible=chosen[key]==true and not (held and g.carry and g.portable[key])
            assert(find(key).visible==visible,key)
        end
    end
    for _,layer in ipairs(view.equipment.layers)do
        local code=find(layer.node)[layer.parameter]
        assert(code and code>0 and code<1)
        for n,axis in ipairs(layer.axes)do
            code=code*layer.sizes[n]
            local index=math.floor(code+1.e-8)
            local g=groups[axis]
            local want=props[axis] or (g.carry and not held and 0 or position(g))
            assert(index==want,layer.parameter)
            code=code-index
        end
        assert(math.abs(code-.5)<1.e-6)
    end
end
verifyOutfit(false)
local used={}
for _,skin in ipairs(master.skins)do
    local slot=skin.slot
    assert(models[skin.model]==slot)
    used[skin.model]=true
    local before,paid=gear.active(slot),store.payload
    assert(gear.preview(skin.key) and gear.active(slot)==skin.key)
    verifyOutfit(false)
    gear.restore()
    assert(gear.active(slot)==before and store.payload==paid)
    unlock("skins",skin)
    blocked=true
    assert(not gear.equip(skin) and gear.active(slot)==(skin.access.kind=="purchase" and skin.key or before))
    blocked=false
    assert(gear.equip(skin) and gear.active(slot)==skin.key)
    verifyOutfit(false)
    gear.hold(true)
    verifyOutfit(true)
    gear.hold(false)
    stats.skins=stats.skins+1
    restart()
    assert(gear.active(slot)==skin.key and profile.selected(slot)==skin.key)
    verifyOutfit(false)
    stats.restoredSkins=stats.restoredSkins+1
end
for id in pairs(models)do assert(used[id],id) end
for slot,g in pairs(groups)do
    if g.optional then
        assert(gear.remove(slot))
        restart()
        assert(gear.active(slot)=="")
        verifyOutfit(false)
        stats.removed=stats.removed+1
    else assert(not gear.remove(slot)) end
end
assert(profile.points()==funds-budget and stats.debited==budget)
local results={}
for key,n in pairs(stats)do results[#results+1]=string.format('"%s":%d',key,n) end
table.sort(results)
return "{"..table.concat(results,",").."}"

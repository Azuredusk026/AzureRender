-- Local clips only. Transport state belongs to the native source, persistent intent to the journal.
Mixer = {}
local source, mix = "azure.audio-source", "azure.audio-mix"
local function index(rows)
    local t = {}
    for _,row in ipairs(rows or {}) do t[row.key]=row end
    return t
end

-- Model-dependent one-shots are isolated by cue. The selected model may be a temporary story override.
local function motionAudio(plan,active,play,stop)
    local pending,bags={},{}
    local drink=plan.drink
    local amount=drink.low+math.floor(math.random()*(drink.high-drink.low))
    local ice=amount>=drink.full and math.random()*100<drink.chance and drink.seconds or 0
    local function advance(dt)
        ice=math.max(0,ice-dt)
        for slot,watch in pairs(pending) do
            if watch.gear.model(slot)~=watch.model then
                stop(watch.keys)
                pending[slot]=nil
            end
        end
    end
    local function pick(group)
        local pool=group.keys
        if group.rotate then
            local bag=bags[group]
            if not bag or #bag==0 then
                bag={}
                for i,key in ipairs(pool) do bag[i]=key end
                bags[group]=bag
            end
            return table.remove(bag,math.min(#bag,1+math.floor(math.random()*#bag)))
        end
        if #pool==1 then return pool[1] end
        for _,key in ipairs(pool) do if active(key) then return end end
        return pool[math.min(#pool,1+math.floor(math.random()*#pool))]
    end
    local function run(event,arg,gear)
        local rule=assert(plan.events[event])
        if rule.ice and ice<=0 then return false end
        if rule.change then
            if rule.change=="consume" then amount=math.max(0,amount-1)
            elseif rule.change=="hot" and amount==0 then amount,ice=drink.full,0 end
            return true
        end
        local group=rule
        if rule.models then
            advance(0)
            local model=gear.model(rule.slot)
            group=rule.models[tostring(model)]
            if not group then return false end
            if rule.stop then pending[rule.slot]={gear=gear,model=model,keys=rule.stop} end
        elseif rule.stop then
            stop(rule.stop)
            return true
        end
        local key=pick(group)
        if not key then return false end
        if group.place then
            local place=rule.fallback
            for _,v in ipairs(rule.places) do if arg==v then place=v break end end
            if place~=group.place then key=group.otherwise end
        end
        local ok=play(key)
        if rule.overlay then run(rule.overlay,arg,gear) end
        return ok
    end
    return run,advance
end

function Mixer.open(graph, catalog, profile, find, setting)
    local active, levels, buses, routes, gates = {}, {}, {}, {}, {}
    local effects, cues, loops, events = index(catalog.interaction), index(catalog.system), index(catalog.loops), index(catalog.events)
    local api = {}
    local function assign(node, bus)
        local n = assert(find(node), "Missing audio node " .. node)
        routes[node] = bus
        n:set(mix, "master", buses.master)
        n:set(mix, "gain", buses[bus])
        n:set(source, "volume", graph.groups[bus])
    end
    local function percent(v)
        return type(v) == "number" and v >= 0 and v <= 100 and math.tointeger(v)
    end
    function api.bus(bus, v)
        if not percent(v) or buses[bus] == nil then return false end
        buses[bus] = v / 100
        for id, role in pairs(routes) do
            if role == bus or bus == "master" then
                find(id):set(mix, bus == "master" and "master" or "gain", buses[bus])
            end
        end
        return true
    end
    local original={}
    function api.filter(frequencies)
        for id,bus in pairs(routes) do
            local hz=frequencies and frequencies[bus]
            if hz then
                local node=find(id)
                if original[id]==nil then original[id]=node:get(mix,"lowPassHz") end
                node:set(mix,"lowPassHz",hz)
            elseif original[id]~=nil then
                find(id):set(mix,"lowPassHz",original[id])
                original[id]=nil
            end
        end
    end
    function api.stop(name)
        local id = graph.channels[name]
        if not id then return end
        local n = find(id)
        n:audio_stop()
        if name ~= "timer" and name ~= "music" then n:set(source,"enabled",false) end
    end
    function api.playing(name)
        local id = graph.channels[name]
        return id and find(id):audio_playing() or false
    end
    function api.position(name)
        local id = graph.channels[name]
        return id and find(id):audio_position() or 0
    end
    local function start(id, asset, gain, repeatClip)
        if not id or not asset then return false end
        local n = find(id)
        n:set(source,"asset",asset)
        n:set(source,"volume",graph.groups[routes[id]] * gain)
        n:set(source,"loop",repeatClip)
        n:set(source,"enabled",true)
        if n:try_audio_play() then return true end
        n:set(source,"enabled",false)
        return false
    end
    local function play(name, asset, gain)
        api.stop(name)
        return start(graph.channels[name],asset,gain or 1,false)
    end
    local voiceAge=math.huge
    local stepMotion
    function api.advance(dt)
        voiceAge=voiceAge+dt
        if stepMotion then stepMotion(dt) end
    end
    function api.voiceAge() return voiceAge end
    function api.say(key)
        if not play("voice",catalog.voices[key]) then return false end
        voiceAge=0
        return true
    end
    function api.cue(key)
        local clip = cues[graph.cues[key]]
        return clip and play("system",clip.asset) or false
    end
    function api.effect(key)
        local clip = effects[key]
        if not clip then return false end
        local id=graph.effectNodes and graph.effectNodes[key]
        if id then
            if find(id):audio_playing() then return false end
            return start(id,clip.asset,catalog.motionAudio.levels[key],false)
        end
        local gain = (catalog.effectVolume or {})[(graph.effects or {})[key] or key]
        return play("interaction",clip.asset,gain)
    end
    if catalog.motionAudio then
        api.motion,stepMotion=motionAudio(catalog.motionAudio,
            function(key)return find(graph.effectNodes[key]):audio_playing() end,
            api.effect,function(keys)
                for _,key in ipairs(keys) do
                    local node=find(graph.effectNodes[key])
                    node:audio_stop()
                    node:set(source,"enabled",false)
                end
            end)
    end
    function api.event(key)
        local clip = events[key]
        return clip and play("event",clip.asset) or false
    end
    function api.marker(key,gain)
        local clip=events[key]
        if not clip then return false end
        for _,id in ipairs(graph.markers or {}) do
            if not find(id):audio_playing() then return start(id,clip.asset,gain,false) end
        end
        return false
    end
    function api.markers(gain)
        for _,id in ipairs(graph.markers or {}) do
            local n=find(id)
            if gain then n:set(source,"volume",graph.groups.ambient*gain)
            else n:audio_stop() n:set(source,"enabled",false) end
        end
    end
    function api.direction(id)
        for _, row in ipairs(catalog.direction or {}) do
            if row.id == id then return play("direction",row.asset) end
        end
        return false
    end

    local function volume(v)
        return math.min(1,math.max(0,tonumber(v) or 1))
    end
    local noise=graph.noise or {}
    function api.noise(component,field,value)
        local route=noise[component]
        if not route or field~=route.field then return end
        local n=find(route.node)
        local gain=volume(value*route.rate)
        if gain==0 then
            n:audio_stop()
            n:set(source,"enabled",false)
        elseif n:audio_playing() then
            n:set(source,"volume",graph.groups.interaction*gain)
        else
            start(route.node,effects[route.sound].asset,gain,false)
        end
    end
    function api.score(name,gain)
        for _,list in ipairs({catalog.direction or {},catalog.music or {}}) do
            for _,row in ipairs(list) do
                if row.title==name then
                    api.stop("direction")
                    return start(graph.channels.direction,row.asset,volume(gain),true)
                end
            end
        end
        return false
    end
    function api.scoreVolume(gain)
        local id=graph.channels.direction
        if id then find(id):set(source,"volume",graph.groups.music*volume(gain)) end
    end
    function api.scene(key,gain)
        if events[key] then return play("event",events[key].asset,volume(gain)) end
        local clip=loops[key]
        if not clip then return false end
        api.stop("scenery")
        return start(graph.channels.scenery,clip.asset,volume(gain),true)
    end
    function api.stage(key,loop)
        api.stop("stage")
        local asset=(catalog.sounds or {})[key] or cues[key] and cues[key].asset
        return start(graph.channels.stage,asset,1,loop==true)
    end
    function api.sound(key)
        return play("system",(catalog.sounds or {})[key])
    end

    local function apply(key,v,buy)
        local id, row = graph.loops[key], loops[key]
        if not id or not row then return false end
        local n = find(id)
        if v then
            if not profile.permitted("environments",gates[key]) and
                    (not buy or buy~=gates[key] or buy.access.kind~="purchase") then return false end
            if not start(id,row.asset,levels[key] / 100,true) then return false end
        else
            n:audio_stop()
            n:set(source,"enabled",false)
        end
        active[key]=v
        return true
    end
    function api.active(key) return active[key] == true end
    function api.level(key,v)
        if v == nil then return levels[key] end
        if not percent(v) or not levels[key] or not profile.permitted("environments",gates[key]) then return false end
        if not profile.preference("mix/level/"..key,v) then return false end
        levels[key]=v
        find(graph.loops[key]):set(source,"volume",graph.groups.ambient * v / 100)
        return true
    end
    function api.change(key,enabled,settings,buy)
        if not graph.loops[key] or (buy and (buy~=gates[key] or profile.permitted("environments",buy))) then
            return false
        end
        local started=enabled and not api.active(key)
        if started and not apply(key,true,buy) then return false end
        settings["mix/on/"..key]=enabled
        local ok
        if buy then ok=profile.purchase("environments",buy,settings)
        else ok=profile.preferences(settings) end
        if not ok then
            if started then apply(key,false) end
            return false
        end
        if not enabled then apply(key,false) end
        return true
    end
    function api.toggle(key) return api.change(key,not api.active(key),{}) end
    buses.master = setting("master",50) / 100
    for bus in pairs(graph.groups) do buses[bus] = setting(bus,50) / 100 end
    for name,node in pairs(graph.channels) do
        local bus = ({event="ambient",direction="music",scenery="ambient",stage="system"})[name] or name
        assign(node,bus)
    end
    for _,id in pairs(graph.effectNodes or {}) do assign(id,"interaction") end
    for _,route in pairs(noise) do assign(route.node,"interaction") end
    if graph.score then api.scoreBus=Score.open(graph,find,start,assign) end
    local speech=graph.channels.voice and find(graph.channels.voice)
    if speech and speech.audio_envelope then
        speech:set(mix,"meter",true)
        function api.voiceEnvelope() return speech:audio_envelope() end
    end
    for _,id in ipairs(graph.markers or {}) do assign(id,"ambient") end
    for _, entry in ipairs(catalog.environments or {}) do
        if entry.loop then gates[entry.loop]=entry end
    end
    for key,id in pairs(graph.loops) do
        assign(id,"ambient")
        levels[key]=percent(profile.get("mix/level/"..key)) or 100
        if profile.get("mix/on/"..key) == true then apply(key,true) end
    end
    return api
end

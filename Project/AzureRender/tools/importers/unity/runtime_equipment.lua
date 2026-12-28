-- One independent selection per Master slot. The scene supplies all bindings.
Equipment = {}

function Equipment.bind(spec, master, profile, resolve)
    local groups, indices, skins, api = {}, {}, {}, {}
    local held = false
    for _,skin in ipairs(master.skins) do skins[skin.key]=skin end
    local function draw(group)
        local chosen = {}
        for _,key in ipairs(group.nodes[indices[group.slot]] or {}) do chosen[key]=true end
        for _,key in ipairs(group.static) do
            local moved = group.carry and held and group.portable[key]
            resolve(key):set("azure.renderable","visible",chosen[key]==true and not moved)
        end
    end
    local function update(slot)
        for _,layer in ipairs(spec.layers) do
            local index,total,changed=0,1,not slot
            for i,id in ipairs(layer.axes) do
                local position=indices[id]
                if groups[id].carry and not held then position=0 end
                index=index*layer.sizes[i]+position
                total=total*layer.sizes[i]
                if id==slot then changed=true end
            end
            if changed then
                resolve(layer.node):set_animation_parameter(layer.parameter,"float",(index+.5)/total)
            end
        end
    end
    for _,group in ipairs(spec.groups) do
        local id = group.slot
        local automatic=profile.episodes and profile.episodes.outfit(id)
        local saved = automatic or profile.selected(id)
        local index = group.initial
        if saved=="" and group.optional then index=0 end
        for i,key in ipairs(group.keys) do
            if key==saved and (automatic==key or profile.permitted("skins",skins[key])) then index=i end
        end
        groups[id],indices[id]=group,index
        draw(group)
    end
    for _,axis in pairs(spec.props or {}) do
        groups[axis.slot],indices[axis.slot]=axis,axis.initial
        for _,node in ipairs(axis.static or {}) do
            resolve(node):set("azure.renderable","visible",axis.initial~=0)
        end
    end
    update()
    function api.visible(role,value)
        local slot=spec.props[role].slot
        local position=value and 1 or 0
        if indices[slot]~=position then
            indices[slot]=position
            for _,node in ipairs(groups[slot].static or {}) do
                resolve(node):set("azure.renderable","visible",value)
            end
            update(slot)
        end
    end
    function api.active(slot)
        return groups[slot].keys[indices[slot]] or ""
    end
    function api.optional(slot)
        return groups[slot].optional
    end
    function api.equip(skin,buy)
        local group=groups[skin.slot]
        if not group or skins[skin.key]~=skin then return false end
        for i,key in ipairs(group.keys) do
            if key==skin.key then
                if not profile.equip(skin,buy) then return false end
                indices[group.slot]=i
                draw(group)
                update(group.slot)
                return true
            end
        end
        return false
    end
    function api.remove(slot)
        local group=groups[slot]
        if not group or not group.optional or not profile.unequip(slot) then return false end
        indices[slot]=0
        draw(group)
        update(slot)
        return true
    end
    local prior={}
    function api.preview(key)
        local skin=skins[key]
        if not skin then return false end
        local slot=skin.slot
        local group=groups[slot]
        for i,name in ipairs(group.keys) do
            if name==key then
                prior[slot]=prior[slot] or indices[slot]
                indices[slot]=i
                draw(group)
                update(slot)
                return true
            end
        end
        return false
    end
    -- Effects are timed from the reader. Delayed replacements start at their
    -- scheduled time, even when multiple cues cross in the same frame.
    local elapsed,byLine,tracks=0,{},{}
    local function output(track,gain)
        if track.gain~=gain then
            track.node:set("azure.material-emission","gain",gain)
            track.gain=gain
        end
    end
    local function resetEffects()
        for _,track in pairs(tracks) do output(track,0) end
        elapsed,byLine,tracks=0,{},{}
    end
    function api.pulse(row,restore)
        local cue=byLine[row.line]
        if not cue or cue.command~=row.op then return false end
        if not restore then
            local queue=tracks[row.op].queue
            local item={start=elapsed+cue.delay,cue=cue}
            local pos=#queue+1
            while pos>1 and item.start<queue[pos-1].start do pos=pos-1 end
            table.insert(queue,pos,item)
        end
        return true
    end
    function api.step(dt,ease)
        elapsed=elapsed+dt
        for _,track in pairs(tracks) do
            local q=track.queue
            while q[1] and q[1].start<=elapsed do track.active=table.remove(q,1) end
            local active=track.active
            if active then
                local t,cue=elapsed-active.start,active.cue
                local tail=t-cue.rise-cue.hold
                if t<cue.rise then output(track,ease(t/cue.rise,track.ease))
                elseif tail<0 then output(track,1)
                elseif tail<cue.fall then output(track,1-ease(tail/cue.fall,track.ease))
                else output(track,0) track.active=nil end
            end
        end
    end
    function api.enter(book)
        resetEffects()
        for command,prop in pairs(spec.props or {}) do
            if prop.scenario and book.type==prop.scenario then
                for key,target in pairs(prop.targets or {}) do
                    if target.controller then
                        tracks[key]={node=assert(resolve(target.controller)),queue={},ease=prop.ease,gain=0}
                    end
                end
                for _,pulse in ipairs(prop.pulses or {}) do
                    if tracks[pulse.command] then byLine[pulse.line]=pulse end
                end
                if prop.preview then assert(api.preview(prop.preview)) end
                api.visible(command,true)
            end
        end
    end
    local replacements={}
    function api.costume(command,key)
        local prop=(spec.props or {})[command]
        if not prop or not prop.active or (key~=prop.active and key~=prop.inactive) then return false end
        local on=key==prop.active
        local swap=prop.swap
        if swap then
            local slot=swap.slot
            local current=skins[api.active(slot)]
            if on and current and current.model==swap.model then
                replacements[command]=indices[slot]
                assert(api.preview(swap.skin))
            elseif not on and replacements[command] then
                indices[slot],replacements[command]=replacements[command],nil
                draw(groups[slot])
                update(slot)
            end
        end
        api.visible(command,on)
        return true
    end
    function api.restore()
        resetEffects()
        for command,prop in pairs(spec.props or {}) do
            if prop.active or prop.scenario then api.visible(command,false) end
        end
        replacements={}
        for slot,position in pairs(prior) do
            local automatic=profile.episodes and profile.episodes.outfit(slot)
            if automatic then
                for i,key in ipairs(groups[slot].keys) do if key==automatic then position=i break end end
            end
            indices[slot]=position
            draw(groups[slot])
            update(slot)
        end
        prior={}
    end
    function api.hold(value)
        if held==value then return end
        held=value
        for _,group in ipairs(spec.groups) do
            if group.carry then draw(group) update(group.slot) end
        end
    end
    return api
end

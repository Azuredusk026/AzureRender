-- Confirm event-scoped controls, overlaps and exits through the mounted reader.
local values,signals={},{}
local function resolve(key)
    return {set=function(_,kind,name,v)
        if kind=="azure.material-emission" then
            assert(name=="gain" and v>=0 and v<=1)
            values[key]=v
            if v>0 then signals[key]=true end
        else assert(kind=="azure.renderable" and name=="visible") end
    end,set_animation_parameter=function() end}
end
local profile={selected=function()return nil end}
local gear=Equipment.bind(equipment,{skins=skins},profile,resolve)
local actor=Actor.open({node="actor",phases={},gestures={}},resolve,gear,{})
local stats={cues=0,targets=0,restored=0,cancelled=0}
local function checkOff()
    for _,v in pairs(values)do assert(v==0)end
end
for _,prop in pairs(equipment.props)do
    for _,cue in ipairs(prop.pulses or {})do
        local row=assert(lines[tostring(cue.line)])
        local key=prop.targets[row.op].controller
        local function begin(restore)
            gear.enter({type=prop.scenario})
            local host=Novel.perform({gear=gear,actor=actor,audio={stop=function()end}})
            assert(not host.command(row,restore))
            return host
        end
        local half=cue.delay+cue.rise*.5
        local host=begin(false)
        host.step(cue.delay*.5)
        checkOff()
        host.step(half-cue.delay*.5)
        local gain=values[key]
        assert(math.abs(gain-actor.ease(.5,prop.ease))<1e-5)
        for id,v in pairs(values)do assert(id==key or v==0)end
        host.step((cue.rise+cue.hold)*.5)
        assert(math.abs(values[key]-1)<1e-5)
        host.step((cue.hold+cue.fall)*.5)
        assert(math.abs(values[key]+actor.ease(.5,prop.ease)-1)<1e-5)
        host.step(cue.fall)
        checkOff()
        host.stop()
        stats.cues=stats.cues+1
        host=begin(false)
        host.step(half)
        assert(values[key]>0)
        host.stop()
        host.step(half)
        checkOff()
        stats.cancelled=stats.cancelled+1
        host=begin(true)
        host.step(half)
        checkOff()
        host.stop()
        stats.restored=stats.restored+1
    end
end
for _ in pairs(signals)do stats.targets=stats.targets+1 end
return string.format('{"cues":%d,"targets":%d,"restored":%d,"cancelled":%d}',
    stats.cues,stats.targets,stats.restored,stats.cancelled)

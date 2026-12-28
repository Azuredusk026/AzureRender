-- Run from stage_evidence.py. Verify cleanup at every authored interruption.
local host,layer,styles={},{},{}
local baseRotation,baseTranslation={4,5,6},{7,8,9}
local camera={rotation=baseRotation,translation=baseTranslation}
local shown,audible
local motion,starts={},{}

function camera:set(_,field,value)
    assert(#value==3 and (field=="rotation" or field=="translation"))
    self[field]=value
end
function camera:get(_,field)return self[field] end
local speech={pitch=1,lowPassHz=0,highPassHz=0,get=camera.get}
function speech:set()error("Pass-through dialogue must preserve the original audio mix") end
function host:find(id)
    if id==config.screenEffects.voice.node then return speech end
    if id==config.screenEffects.camera.node then return camera end
end
function host:set(key,field,value)
    if type(value)=="number" then assert(value>=0 and value<=1) end
    layer[key.."."..field]=value
end
function host:ui_class(id,style,value)
    assert(id==config.directions.projection.id)
    local key,index=style:match("^(%a+)%-(%d+)$")
    assert(tonumber(index)<=config.directions.projection.phases[key].frames)
    styles[style]=value
end
function host:ui_visible(id,on)
    assert(id==config.directions.projection.id)
    shown=on
end
local noise,heard,positive={},{},0
local audio={}
function audio.noise(component,field,value)
    if (field=="opacity" or field=="ratio") and component~="azure.screen-chromatic" then
        noise[component]=value
        if value>0 then heard[component]=true positive=positive+1 end
    end
end
function audio.stage(key,loop)
    assert(sounds[key] and not loop)
    starts[#starts+1]=key
    audible=true
end
function audio.stop(name)assert(name=="stage") audible=false end
local account={audio=audio,actor={pose=function(body)motion[#motion+1]=body end}}
local function clean()
    assert(not shown and not audible)
    for _,active in pairs(styles)do assert(not active)end
    for key,v in pairs(layer)do assert(not v or v==0,key)end
    for key,v in pairs(noise)do assert(v==0,key)end
    assert(camera.rotation==baseRotation and camera.translation==baseTranslation)
end
local samples=0
local blur=config.screenEffects.camera.blur
if blur then
    local function cameraCue()
        local track=Direction.media(host,config,account)
        assert(track.command({op="DirectionGameStartCamera",args={}}))
        return track
    end
    local track=cameraCue()
    local t=0
    for _,key in ipairs(blur.keys) do
        track.step(key.time-t)
        t=key.time
        assert(math.abs(layer["azure.screen-blur.weight"]-key.value)<1.e-6)
        samples=samples+1
    end
    track.stop()
    clean()
    for _,key in ipairs(blur.keys) do
        track=cameraCue()
        track.step(key.time)
        track.stop()
        clean()
        track.step(60)
        clean()
    end
    starts,motion={},{}
end
local count,restored=0,0
for _,story in ipairs(stories)do
    local function section(restore,limit)
        local before,previous,soundsBefore=#starts,#motion,positive
        local track=Direction.media(host,config,account)
        for i=1,limit do
            local cue=story.rows[i]
            assert(track.command(cue,restore),story.name.." @ "..cue.line)
            if not restore then track.step((i%4+1)*.037)end
        end
        if restore then
            assert(before==#starts and previous==#motion and positive==soundsBefore)
            restored=restored+1
        end
        track.stop()
        clean()
        track.step(60)
        clean()
    end
    for i=1,#story.rows do
        section(false,i)
        section(true,i)
        count=count+1
    end
end
local totals={}
for _,key in ipairs(starts)do totals[key]=true end
local channels=0
for _ in pairs(totals)do channels=channels+1 end
local layers=0
for _ in pairs(heard)do layers=layers+1 end
return string.format('{"interrupted":%d,"programs":%d,"restored":%d,"uniqueSounds":%d,'
    ..'"cameraStarts":%d,"noiseLayers":%d,"blurKeys":%d}',count,#stories,restored,channels,#motion,layers,samples)

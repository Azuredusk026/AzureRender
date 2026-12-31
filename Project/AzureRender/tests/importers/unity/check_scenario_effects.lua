-- Screen and camera timing plus independent voice filtering.
dofile("assets_public/importers/unity/runtime/runtime_scenario_effects.lua")
local function node()
    local n={data={}}
    function n:set(layer,key,value) self.data[layer.."."..key]=value end
    function n:get(layer,key) return self.data[layer.."."..key] end
    return n
end
local function open(blur)
    local host,speech,camera=node(),node(),node()
    local log={}
    function host:find(id)
        if id=="voice" then return speech elseif id=="camera" then return camera end
    end
    function host:ui_visible(id,on) assert(id=="share") log[#log+1]=on and "start" or "finish" end
    local bus="azure.audio-mix"
    for k,v in pairs({gain=.2,master=.9,pitch=1,lowPassHz=0,highPassHz=0,meter=true}) do speech:set(bus,k,v) end
    camera:set("azure.transform","rotation",{0,9,0})
    local plan={voice={node="voice",pitch=.95,lowPassHz=2000,highPassHz=400},sharing="share",
        camera={node="camera",samples={{0,9,0},{10,9,0},{0,9,0}},duration=2}}
    plan.camera.blur=blur
    local fx=ScenarioEffects.open(host,plan)
    local function get(name,key) return host:get("azure.screen-"..name,key or "ratio") end
    local function cue(name,a,b,c,restore)
        return fx.command({op=name,args={a,b,c}},restore)
    end
    return fx,cue,get,speech,camera,log
end
local fx,cue,get,voice,cam,log=open()
local mix="azure.audio-mix"
assert(cue("VoiceDefectRatio","0.2","0.01","isSine"))
assert(cue("DirectionChromaticAberration",".2","2","isSine"))
assert(cue("DirectionMonochromeNoise",".05","2","isSine"))
assert(cue("DirectionBlackOut","1","-1","1"))
assert(get("blackout")==1 and get("blackout","blind"))
fx.step(.5)
assert(get("chromatic")==.05 and get("noise","opacity")==.0125)
assert(voice:get(mix,"lowPassHz")<20000 and voice:get(mix,"highPassHz")==80)
assert(voice:get(mix,"meter") and voice:get(mix,"gain")==.2)
assert(cue("SetDirectionDelaySeconds",".7"))
assert(cue("DirectionGlitch1",".5","1"))
assert(cue("SetDirectionDelaySeconds",".7"))
assert(cue("DirectionScreenMove",".5","1"))
assert(cue("DirectionGameStartCamera"))
fx.step(.6)
assert(not get("glitch") and not get("move"))
fx.step(.1)
assert(get("glitch")==.5 and get("glitch","cameraActive") and get("move")==.5)
assert(math.abs(cam:get("azure.transform","rotation")[1]-7)<1.e-6)
fx.step(1)
assert(get("glitch")==0 and not get("glitch","cameraActive") and get("move")==0)
fx.step(.4)
assert(cam:get("azure.transform","rotation")[1]==0)
assert(cue("DirectionAdjustAllUnstable",".6","0"))
assert(get("blackout","unstable")==.6 and get("noise","unstable")==.6)
assert(cue("ScreenSharing_1_Play") and cue("ScreenSharing_1_End"))
assert(not cue("StartEndCredits") and not cue("FinishEndCredits"))
assert(table.concat(log,",")=="start,finish")
assert(cue("CameraStop_1","0","0.2") and get("frame-hold","active"))
assert(cue("SetDirectionDelaySeconds",".05") and cue("DirectionScreenMove","1","1"))
assert(cue("SetDirectionDelaySeconds",".1") and cue("DirectionScreenMove",".7","2"))
fx.step(1.1)
assert(get("move")==.7 and not get("frame-hold","active"))
assert(cue("DirectionBlackOut","1","1","0",true) and get("blackout")==0)
assert(cue("DirectionMonochromeNoise",".2","10","0",true) and get("noise","opacity")==.2)
assert(cue("SetDirectionDelaySeconds","1") and cue("DirectionGlitch1",".2","-1"))
cue("DirectionGameStartCamera")
fx.step(.4)
fx.stop()
fx.step(2)
for _,k in ipairs({"glitch","blackout","move","chromatic"}) do assert(get(k)==0) end
assert(get("noise","opacity")==0 and not get("blackout","blind") and not get("glitch","cameraActive"))
assert(cam:get("azure.transform","rotation")[1]==0 and voice:get(mix,"pitch")==1)
assert(voice:get(mix,"lowPassHz")==0 and voice:get(mix,"highPassHz")==0 and voice:get(mix,"gain")==.2)
local function chunk(count)
    local track,set,read=open()
    set("DirectionMonochromeNoise",".2","2","0")
    set("SetDirectionDelaySeconds",".25")
    set("DirectionChromaticAberration",".6","1.5","InOutSine")
    for _=1,count do track.step(1/count) end
    return read("noise","opacity"),read("chromatic")
end
for _,n in ipairs({1,30,60,144}) do
    local a,b=chunk(n)
    assert(math.abs(a-.15)<1.e-6 and math.abs(b-.3)<1.e-6)
end

-- The optical transition can outlast the camera. Seeking or stopping must
-- clear it even when the camera has already reached its resting position.
local volume={duration=3,keys={
    {time=0,value=.6,step=true},{time=.25,value=.4,outgoing=0},
    {time=.75,value=.8,incoming=0,outgoing=0},{time=1,value=.5,holdPrevious=true,outgoing=0},
    {time=3,value=0,incoming=0}}}
for _,n in ipairs({1,30,60,144}) do
    local f,doCue,read,_,camera=open(volume)
    local function after(dt,expected)
        for _=1,n do f.step(dt/n) end
        assert(math.abs(read("blur","weight")-expected)<1.e-6)
    end
    assert(doCue("DirectionGameStartCamera"))
    after(0,.6)
    after(.125,.6)
    after(.125,.4)
    after(.25,.6)
    after(.375,.8)
    after(.125,.5)
    after(1.5,.078125)
    assert(camera:get("azure.transform","rotation")[1]==0)
    f.stop()
    after(.5,0)
    assert(doCue("DirectionGameStartCamera"))
    after(3,0)
    assert(doCue("DirectionGameStartCamera",nil,nil,nil,true))
    after(.1,0)
end

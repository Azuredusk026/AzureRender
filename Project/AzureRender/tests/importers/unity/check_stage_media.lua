dofile("assets_public/importers/unity/runtime/runtime_direction.lua")
dofile("assets_public/importers/unity/runtime/runtime_scenario_effects.lua")
local writes,visible,classes,audio={},false,{},{}
local camera={rotation={1,2,3},translation={4,5,6}}
function camera:set(_,key,value) self[key]=value end
function camera:get(_,key) return self[key] end
local speech={pitch=1,lowPassHz=0,highPassHz=0,get=camera.get}
function speech:set()error("Source voice command must not change the mix") end
local player={}
function player:find(name) return ({camera=camera,voice=speech})[name] end
function player:set(group,name,value) writes[group.."/"..name]=value end
function player:ui_visible(id,on) assert(id=="share") visible=on end
function player:ui_class(id,name,on) assert(id=="share") classes[name]=on end
local cfg={directions={projection={id="share",opening={body=78,position={2,3,4},sound="bell"},
    phases={enter={duration=1,frames=12},loop={duration=.5,frames=6},leave={duration=1,frames=12}}}},
    screenEffects={voice={node="voice"},camera={node="camera",samples={{0,0,0},{10,10,10}},duration=1}}}
local account={actor={pose=function(value)writes.motion=value end},
    audio={stage=function(name,loop)audio.name=name audio.loop=loop end,
        stop=function(name)assert(name=="stage")audio.name=nil end}}
local media=Direction.media(player,cfg,account)
local function command(op,args,restore)return media.command({op=op,args=args},restore)end
assert(command("VoiceDefectRatio",{"1","1"}))
assert(command("DirectionGameStartCamera"))
assert(writes.motion==78 and camera.translation[1]==2 and audio.name=="bell")
media.step(.5)
assert(camera.rotation[2]==5)
media.step(.5)
assert(camera.rotation[2]==2 and camera.translation[1]==4)
assert(command("ScreenSharing_1_Play"))
assert(visible and classes["enter-0"])
assert(command("PlaySE",{"noise","1","0.5","1"}))
media.step(.25)
assert(audio.name=="bell" and classes["enter-3"])
media.step(.25)
assert(audio.name=="noise" and audio.loop)
media.step(.75)
assert(visible and classes["loop-3"] and not classes["enter-0"])
media.step(.25)
assert(audio.name==nil and classes["loop-0"])
assert(command("ScreenSharing_1_End"))
assert(visible and classes["leave-0"])
media.step(1.1)
assert(not visible and not classes["leave-0"])
assert(command("ScreenSharing_1_Play",nil,true) and visible and classes["loop-0"])
assert(command("ScreenSharing_1_End",nil,true) and not visible)
assert(command("PlaySE",{"noise","0","0","2"},true) and audio.name==nil)
assert(command("DirectionGameStartCamera",nil,true) and camera.translation[1]==4)
assert(command("DirectionGameStartCamera"))
assert(command("ScreenSharing_1_Play"))
assert(command("DirectionBlackOut",{"1","-1","1"}))
assert(command("SetDirectionDelaySeconds",{"1"}))
assert(command("DirectionGlitch1",{"1","-1","0"}))
assert(not command("Text"))
media.step(.2)
assert(writes["azure.screen-blackout/blind"] and math.abs(camera.rotation[1]-2)<1e-10)
media.stop()
media.step(4)
assert(not visible and audio.name==nil and camera.rotation[3]==3 and camera.translation[2]==5)
assert(not writes["azure.screen-blackout/blind"] and writes["azure.screen-glitch/ratio"]==0)
for _,on in pairs(classes) do assert(not on) end

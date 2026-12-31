dofile("assets_public/importers/unity/runtime/runtime_scene_flow.lua")
local active,loaded,preload,failed,quit,canvas,buttons,controls
local request="assets:/content.azurelevel"
local player={}
function player:preload_level(uri) assert(uri==request) preload=(preload or 0)+1 failed="" end
function player:level_ready(uri) assert(uri==request) return active end
function player:level_load_error() return failed end
function player:cancel_level_load() active=nil end
function player:load_level(uri) assert(active and uri==request) loaded=(loaded or 0)+1 end
function player:request_player_exit() quit=true end
function player:ui_class(id,key,value) assert(id=="flow-canvas") if value then canvas=key end end
function player:ui_visible(id,value) controls[id]=value end
function player:ui_text(id,value) controls[id]=value end
function player:pressed(action) return buttons==action end

local profile={get=function(id,default) return "fr" end}
local seen={}
function profile.seen(key) return seen[key] end
local spec={stage="transition",target=request,minimumSeconds=1,finishSeconds=.75,language="lang",locale="de",
            messages={problem={de="?",fr="Erreur"},accept={de="ok",fr="Oui"},exit={de="X",fr="Non"}},
            special={ids={"alpha","beta"},next=2},states={}}
for _,label in ipairs({"loop","finish","error","errorReveal","reveal","exit"}) do
    spec.states[label]={frames=4,duration=.5}
end
local function start()
    active,loaded,preload,failed,quit,canvas,buttons,controls=nil,nil,nil,"",nil,nil,nil,{}
    return SceneFlow.load(player,spec,profile)
end
local api=start()
api.step(.25)
assert(preload==1 and not loaded)
for _=1,10 do api.step(.25) end
assert(not loaded and canvas:match("^loop"))
active=true
api.step(.25)
assert(canvas=="finish-0")
api.step(.25)
api.step(.25)
assert(not loaded)
api.step(.25)
assert(loaded==1)
api.step(.25)
assert(loaded==1)

seen.alpha=true
api=start()
api.step(.25)
active=true
api.step(.25)
api.step(.25)
assert(not loaded and canvas:match("^loop"))
api.step(.25)
assert(canvas=="error-0" and not controls["flow-help"])
for _=1,4 do api.step(.25) end
assert(loaded==1)
local curtain=SceneFlow.room(player,spec,profile)
assert(curtain.step(.25) and canvas:match("^errorReveal"))
assert(not curtain.step(.25) and controls["flow-canvas"]==false)
curtain.leave()
assert(controls["flow-canvas"] and not quit)
curtain.step(.25)
curtain.step(.25)
assert(quit)
seen.beta=true
assert(not SceneFlow.special(spec,profile))

api=start()
api.step(.25)
failed="local asset unavailable"
api.step(.25)
assert(controls["flow-help"] and controls["flow-problem"]=="Erreur" and controls["flow-retry"]=="Oui")
buttons="ui.click:flow-retry"
api.step(.25)
buttons=nil
api.step(.25)
assert(preload==2 and not loaded and not controls["flow-help"])
failed="bad resource"
api.step(.25)
buttons="ui.click:flow-quit"
api.step(.25)
assert(quit)
spec.stage="assets"
spec.counts={things=2}
local ok=pcall(SceneFlow.load,player,spec,profile,{things={1}})
assert(not ok)
api=SceneFlow.load(player,spec,profile,{things={1,2}})
active,failed,loaded,buttons=true,"",nil,nil
api.step(.25)
api.step(.25)
assert(loaded==1)

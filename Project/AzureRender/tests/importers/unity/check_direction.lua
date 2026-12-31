dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
dofile("assets_public/importers/unity/runtime/runtime_direction.lua")
local visible,classes,stored,said,poses={},{},{},{},{}
local player={}
function player:ui_visible(k,v) visible[k]=v end
function player:ui_class(k,c,v)
    classes[k]=classes[k] or {}
    classes[k][c]=v
end
local stage={id="dlg"}
local cfg={stage=stage,cover={"hud"},directions={prompt="guide",fade="shade",opacitySteps=32,
    credits={id="scroll",pages=2,period=7,ramp=1,hold=3,fade=2},
    focus={Hint={id="spot",duration=3.5,frames=105}}}}
local progress={story=function(k)return stored[k]end}
function progress.saveStory(fields) for k,v in pairs(fields) do stored[k]=v end return true end
function progress.complete(k,fields) stored[k]=true return progress.saveStory(fields) end
local call,restored=0,0
local function start(replay,fromShelf)
    local director=Direction.open(player,cfg,"actor")
    local host=Novel.perform({gear={restore=function() restored=restored+1 end},
        scenery={restore=function()end},actor={pose=function(...)poses[#poses+1]={...}end,release=function()end},
        audio={say=function(k) said[#said+1]=k return true end,score=function(name) call=call+1 end,
               stop=function()end},direction=director,archive=fromShelf})
    local book={id="end",rows={
        {op="TalkLogOnlyPlayBGM",args={"Opening","0"}},
        {op="Text",body=17,face=5,text="hello",args={"1.25","2","0"}},
        {op="ReadNextForScript"},{op="Hint"},
        {op="Text",body=1,text="bye",args={"0","1","0"}},
        {op="BlackFadeOut",args={"2.5"}},{op="WaitForSeconds",args={"1"}},
        {op="StartEndCredits"},{op="FinishEndCredits"},{op="Text",text="back"},{op="EndScenario"}}}
    return Novel.start(book,progress,host,replay),host,director
end
local session,host,director=start(true,false)
assert(call==0 and session.state.kind=="lead" and #said==0)
assert(poses[1][1]==17 and poses[1][2]==5 and not poses[1][4])
session.tick(.75)
assert(#said==0)
session.tick(.5)
assert(session.state.kind=="line" and said[1]=="hello")
assert(poses[2][1]==nil and poses[2][4])
session.advance()
assert(session.state.kind=="cue" and visible.guide and visible.actor)
session.tick(200)
assert(session.state.kind=="cue" and classes.dlg["actor-input"])
session.advance()
assert(session.state.kind=="wait" and not visible.actor and not visible.guide and visible.spot)
assert(not classes.hud["modal-covered"])
session.tick(1)
assert(classes["spot-pointer"]["pose-30"])
session.tick(2.5)
assert(session.state.kind=="line" and not visible.spot and classes.hud["modal-covered"] and not stored["end"])
assert(said[2]=="bye")
host.stop()
session,host,director=start(false,true)
assert(call==1 and session.state.kind=="line" and said[#said]=="bye" and not visible.spot)
session.advance()
session.tick(1.25)
assert(visible.shade and classes.shade["stage-alpha-16"])
session.tick(1.25)
assert(visible.shade and classes.shade["stage-alpha-32"] and session.state.remaining==1)
session.tick(1)
session.tick(.5)
assert(visible["scroll-1"] and classes["scroll-1"]["stage-alpha-16"])
session.tick(4.5)
assert(classes["scroll-1"]["stage-alpha-16"])
session.tick(3)
assert(not visible["scroll-1"] and visible["scroll-2"] and classes["scroll-2"]["stage-alpha-32"])
session.tick(6)
assert(not visible["scroll-2"] and not visible.shade and said[#said]=="back")
assert(not stored["end"])
session.advance()
assert(stored["end"] and stored["route/end"]=="")
host.stop()
session,host=start(true,false)
session.advance() -- reveal the delayed text without repeating the body trigger
assert(session.state.kind=="line")
session.advance()
session.advance()
assert(visible.spot)
host.stop()
assert(not visible.spot and not visible.shade and not visible.guide and not visible.actor)
assert(classes.hud["modal-covered"] and not classes.dlg["actor-input"])

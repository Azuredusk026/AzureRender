dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_mixer.lua")
local values = {}
local allow = true
local store={}
function store:read_save(k) return values[k] end
function store:try_write_save(k,v) if allow then values[k]=v end return allow end
local nodes={}
local function get(id)
    if nodes[id] then return nodes[id] end
    local n={starts=0}
    function n:set(c,k,v) self[k]=v end
    function n:get(c,k) return self[k] or 0 end
    function n:audio_stop() self.playing=false end
    function n:audio_playing() return self.playing end
    function n:try_audio_play()
        assert(self.enabled and self.asset and self.volume and self.gain and self.master)
        if self.fail then return false end
        self.playing=true
        self.starts=self.starts+1
        return true
    end
    nodes[id]=n
    return n
end
local graph={groups={system=.6,interaction=.8,voice=.7,ambient=.5,music=.95,timer=.9},
             channels={system="short",voice="say",interaction="movement",music="song",timer="chimes"},
             loops={wind="a",waves="b",rain="c"},cues={click="Tick"}}
local data={system={{key="Tick",asset="click.wav"}},interaction={{key="Page",asset="page.ogg"}},
     voices={opening="dialogue.ogg"},loops={{key="waves",asset="waves.ogg"},{key="rain",asset="rain.ogg"},
     {key="wind",asset="wind.ogg"}},environments={
        {key="f",loop="wind",access={kind="free"}},
        {key="g",loop="waves",access={kind="free"}},
        {key="h",loop="rain",access={kind="story",chapter="unlock"}}}}
local function start()
    local p=Progress.open(store,"audio",{thresholds={1},after=3000})
    return Mixer.open(graph,data,p,get,function(role) return role=="master" and 40 or 80 end),p
end
graph.channels.stage="presentation"
data.sounds={project="share.wav"}
graph.noise={snow={node="s1",field="opacity",rate=.5,sound="Page"},
             wave={node="s2",field="ratio",rate=3,sound="Page"}}
local ui,p=start()
assert(not nodes.s1.enabled and nodes.s2.gain==.8)
ui.noise("snow","unstable",1)
assert(not nodes.s1.playing)
ui.noise("snow","opacity",.2)
ui.noise("snow","opacity",.5)
ui.noise("wave","ratio",.9)
assert(nodes.s1.starts==1 and nodes.s1.volume==.2 and nodes.s2.volume==.8)
assert(nodes.s1.asset=="page.ogg" and not nodes.s1.loop)
ui.noise("snow","opacity",0)
assert(not nodes.s1.playing and not nodes.s1.enabled and nodes.s2.playing)
ui.noise("wave","ratio",0)
assert(not nodes.s2.playing)
assert(ui.stage("Tick",false) and nodes.presentation.asset=="click.wav" and not nodes.presentation.loop)
assert(ui.cue("click") and ui.stage("project",true) and nodes.presentation.playing and nodes.short.playing)
assert(nodes.presentation.asset=="share.wav" and nodes.presentation.loop)
ui.bus("system",45)
assert(nodes.presentation.gain==.45 and nodes.short.gain==.45)
ui.stop("stage")
assert(not nodes.presentation.playing and nodes.short.playing)
assert(not ui.stage("missing.ogg") and not nodes.presentation.enabled)
assert(not next(values) and not ui.active("wind"))
assert(ui.toggle("wind") and ui.toggle("waves"))
assert(nodes.a.playing and nodes.b.playing and nodes.a.loop and nodes.b.loop)
assert(nodes.a.volume==.5 and nodes.a.gain==.8 and nodes.a.master==.4)
assert(ui.level("wind",35) and nodes.a.volume==.175 and nodes.b.volume==.5)
ui.bus("ambient",25)
assert(nodes.b.gain==.25 and nodes.a.gain==.25 and nodes.b.starts==1)
assert(not ui.toggle("rain"))
assert(ui.toggle("wind") and not nodes.a.playing and nodes.b.playing)
allow=false
assert(not ui.toggle("waves") and nodes.b.playing)
assert(not ui.level("waves",30) and nodes.b.volume==.5)
allow=true
assert(p.complete("unlock"))
get("c").fail=true
assert(not ui.toggle("rain") and not ui.active("rain"))
assert(ui.cue("click") and nodes.short.asset=="click.wav")
assert(ui.effect("Page") and nodes.movement.asset=="page.ogg")
assert(ui.say("opening") and nodes.say.asset=="dialogue.ogg")
assert(not ui.say("missing") and not nodes.say.playing)
assert(nodes.song.master==.4 and nodes.chimes.gain==.8)
ui.bus("master",0)
assert(nodes.b.master==0 and nodes.song.master==0 and nodes.movement.master==0)
nodes={}
ui,p=start()
assert(ui.active("waves") and nodes.b.playing and not ui.active("rain") and not ui.active("wind"))
assert(ui.toggle("wind") and nodes.a.volume==.175 and nodes.b.starts==1)
assert(ui.toggle("rain") and nodes.c.playing)

data.music={{title="Song",asset="song.ogg"}}
data.direction={{title="Score",asset="score.ogg"}}
data.sounds={ring="ring.ogg"}
graph.channels.direction="score"
graph.channels.scenery="scene"
ui,p=start()
assert(ui.score("Song",.5) and nodes.score.playing and nodes.score.loop and nodes.score.volume==.475)
assert(ui.score("Score",.6) and nodes.score.asset=="score.ogg")
assert(ui.scene("wind",.3) and nodes.scene.loop and nodes.scene.volume==.15)
assert(ui.sound("ring") and nodes.short.asset=="ring.ogg")
assert(not ui.score("Wrong",1) and not ui.scene("Test",1))
ui.stop("scenery")
assert(nodes.b.playing and nodes.c.playing and not nodes.scene.playing)

-- Meter the speech route only on hosts that publish this optional binding.
assert(ui.voiceEnvelope==nil and nodes.say.meter==nil)
function nodes.say:audio_envelope() return self.amplitude or 0 end
ui,p=start()
assert(nodes.say.meter==true and ui.voiceEnvelope()==0)
for name,node in pairs(nodes)do if name~="say" then assert(not node.meter)end end
assert(ui.say("opening"))
nodes.say.amplitude=.37
assert(ui.voiceEnvelope()==.37)
assert(ui.bus("voice",0) and ui.voiceEnvelope()==.37)

get("short").lowPassHz=4100
ui.filter({system=2500,ambient=6200,interaction=5000})
assert(nodes.short.lowPassHz==2500 and nodes.s1.lowPassHz==5000 and nodes.s2.lowPassHz==5000)
assert(nodes.b.lowPassHz==6200 and not nodes.chimes.lowPassHz and not nodes.say.lowPassHz)
ui.filter({system=1200})
assert(nodes.short.lowPassHz==1200 and nodes.b.lowPassHz==0 and nodes.s1.lowPassHz==0)
ui.filter(nil)
assert(nodes.short.lowPassHz==4100 and nodes.b.lowPassHz==0)

-- Independent conditioned one-shots stay in the same interaction mix.
do
    local roll=.1
    local random=math.random
    math.random=function()return roll end
    local keyboard={slot=2,models={["12"]={keys={"a","b"}},["13"]={keys={"c"}}},stop={"a","b","c"}}
    local cup={slot=1,models={["5"]={keys={"tray"},place="table",otherwise="pot"}},
        places={"table","dispenser"},fallback="table",overlay="extra"}
    local motion={drink={low=5,high=6,full=5,chance=50,seconds=8},
        events={start=keyboard,stop={stop=keyboard.stop},cup=cup,extra={keys={"ice"},ice=true},
        shuffle={keys={"one","two"},rotate=true,ice=true},walk={keys={"step"}},endWalk={stop={"step"}}},
        levels={a=.7,b=.6,c=.5,step=.25,tray=1,pot=1,one=1,two=1,ice=1}}
    graph.effectNodes={}
    for key in pairs(motion.levels) do
        graph.effectNodes[key]="fx_"..key
        data.interaction[#data.interaction+1]={key=key,asset=key..".ogg"}
    end
    data.motionAudio=motion
    local model=12
    local gear={model=function(slot)return slot==2 and model or 5 end}
    local fx=start()
    assert(fx.motion("start","",gear) and nodes.fx_a.playing and not nodes.fx_b.playing)
    assert(not fx.motion("start","",gear) and nodes.fx_a.starts==1)
    assert(fx.motion("walk","",gear) and nodes.fx_step.playing and nodes.fx_a.playing)
    assert(math.abs(nodes.fx_step.volume-.8*.25)<.0001)
    roll=.8
    model=13
    fx.advance(.2)
    assert(not nodes.fx_a.playing and nodes.fx_step.playing)
    assert(fx.motion("start","",gear) and nodes.fx_c.playing)
    fx.motion("endWalk","",gear)
    assert(not nodes.fx_step.playing and nodes.fx_c.playing)
    fx.motion("stop","",gear)
    assert(not nodes.fx_c.playing)
    assert(fx.motion("cup","other",gear) and nodes.fx_tray.playing and nodes.fx_ice.playing)
    assert(fx.motion("cup","dispenser",gear) and nodes.fx_pot.playing)
    assert(fx.motion("shuffle") and fx.motion("shuffle") and nodes.fx_one.playing and nodes.fx_two.playing)
    assert(fx.bus("interaction",16) and nodes.fx_c.gain==.16 and nodes.fx_pot.gain==.16)
    nodes.fx_ice:audio_stop()
    fx.advance(7.8)
    assert(not fx.motion("extra") and not nodes.fx_ice.playing)
    math.random=random
end

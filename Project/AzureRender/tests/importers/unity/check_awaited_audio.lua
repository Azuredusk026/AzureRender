-- Independent clip completion, scheduled gaps, missing devices and refill decisions.
dofile("assets_public/importers/unity/runtime/runtime_mixer.lua")
local nodes={}
local graph={groups={interaction=1},channels={},loops={},effectNodes={}}
local rule={
    events={consume={change="consume"},pour={change="hot"},ring={ice=true,keys={"ring"}}},
    drink={low=0,high=1,full=3,chance=50,seconds=4,interval=7,heat=3},
    sequences={series={{key="a",delay=0},{key="b",delay=.5},{key="c",delay=.25}},
               other={{key="d",delay=2}}},
    predicates={busy={sequences={"series","other"},sounds={"a","ring"}},voice={sequences={},sounds={"b"}}},
    levels={}
}
local data={motionAudio=rule,interaction={}}
local played,attempted={},{}
for _,k in ipairs({"a","b","c","d","ring"}) do
    local n={}
    function n:set(_,key,v)self[key]=v end
    function n:audio_stop()self.active=false end
    function n:audio_playing()return self.active end
    function n:try_audio_play()
        attempted[k]=(attempted[k] or 0)+1
        if self.missing then return false end
        self.active=true
        played[#played+1]=k
        return true
    end
    nodes[k]=n
    graph.effectNodes[k]=k
    rule.levels[k]=.9
    data.interaction[#data.interaction+1]={key=k,asset=k}
end
local random=math.random
local value=0
math.random=function()return value end
local mixer=Mixer.open(graph,data,{},function(id)return nodes[id]end,function()return 50 end)
assert(mixer.motion("series") and mixer.waiting("busy") and not mixer.waiting("voice"))
assert(not mixer.motion("series"))
assert(mixer.motion("other"))
mixer.advance(5)
assert(nodes.a.active and nodes.d.active and not nodes.b.active)
nodes.a:audio_stop()
mixer.advance(0)
mixer.advance(.49)
assert(not nodes.b.active and mixer.waiting("busy"))
mixer.advance(.02)
assert(mixer.waiting("voice") and nodes.b.active)
nodes.c.missing=true
nodes.d:audio_stop()
nodes.b:audio_stop()
mixer.advance(0)
mixer.advance(1)
mixer.advance(1)
assert(not mixer.waiting("voice") and not mixer.waiting("busy") and attempted.c==1)
assert(table.concat(played)=="adb" and not mixer.motion("ring"))
assert(mixer.refill()=="cold")
value=.9
assert(mixer.refill()=="cold" and mixer.refill("cold") and not mixer.refill("cold"))
assert(not mixer.hot() and mixer.motion("ring") and mixer.waiting("busy"))
for _=1,3 do mixer.motion("consume") end
nodes.ring:audio_stop()
mixer.advance(4.5)
assert(not mixer.refill() and not mixer.waiting("busy") and not mixer.motion("ring"))
mixer.advance(2.51)
assert(mixer.refill()=="hot" and not mixer.refill("cold"))
assert(not mixer.hot() and mixer.motion("pour") and mixer.hot() and not mixer.refill())
mixer.advance(2.75)
assert(mixer.hot())
mixer.advance(.25)
assert(not mixer.hot() and not mixer.refill())
mixer.advance(5)
for _=1,3 do mixer.motion("consume") end
assert(mixer.refill()=="hot")
assert(mixer.motion("pour") and mixer.hot())
assert(mixer.motion("consume") and not mixer.hot())
assert(mixer.motion("series") and mixer.motion("other"))
mixer.cancelMotion("series")
assert(not nodes.a.active and not nodes.d.active and mixer.waiting("busy"))
mixer.advance(2)
assert(nodes.d.active and not nodes.b.active)
mixer.cancelMotion("other")
mixer.advance(2)
assert(not mixer.waiting("busy") and not nodes.b.active)
math.random=random

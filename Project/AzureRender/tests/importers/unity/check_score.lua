dofile("assets_public/importers/unity/runtime/runtime_mixer.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
dofile("assets_public/importers/unity/runtime/runtime_score.lua")

local nodes,track={},nil
local function find(id)
    if nodes[id] then return nodes[id] end
    local n={count=0}
    function n:set(_,field,value)
        if field=="gainFadeMs" then assert(math.tointeger(value) and 0<=value and value<=10000) end
        self[field]=value
    end
    function n:try_audio_play()
        assert(self.asset and self.enabled and self.volume>=0)
        self.count=self.count+1
        self.active=true
        return true
    end
    function n:audio_stop() self.active=false end
    function n:audio_playing() return self.active end
    nodes[id]=n
    return n
end
local graph={groups={music=.5,ambient=.7},loops={},channels={scenery="bed",direction="score"},
    score={fadePrevious=1.5,beds={"bed","bed-2"},cues={
        ["1"]={asset="song",offset=13,loop=false,gain=.6,fade=25},
        ["2"]={asset="song",offset=0,loop=false,gain=.6,fade=5},
        ["3"]={asset="song",gain=0,fade=2,adjust=true},
        ["4"]={asset="rain",loop=true,bed="bed",gain=.4,offset=0,fade=1.5},
        ["5"]={asset="frog",loop=true,bed="bed-2",gain=.2,offset=0,fade=1.5},
        ["6"]={asset="opening",loop=true,gain=1,offset=0,fade=1.5},
        ["7"]={track=3},
        ["8"]={asset="song",gain=0,fade=20,adjust=true}
    }}}
local audio=Mixer.open(graph,{}, {},find,function()return 75 end)
local function play(shelf)
    return Novel.perform({audio=audio,archive=shelf,actor={release=function()end},
        gear={restore=function()end},playlist=function(i)track=i end})
end
local function row(n)
    local op=({"PlayBGM","PlayBGM","ChangeVolumeBGM","PlayAmbientBGM","PlayAmbientBGM",
        "TalkLogOnlyPlayBGM","PlayMusicServiceBGM","ChangeVolumeBGM"})[n]
    return {op=op,line=n,args={"same-name","0"}}
end
local host=play(false)
local score=nodes.score
host.command(row(6))
assert(score.count==0)
host.command(row(1))
assert(score.asset=="song" and score.count==1 and not score.loop and score.startOffsetSeconds==13)
local function sample(ms,volume)
    assert(score.gainFadeMs==ms and math.abs(score.volume-volume)<.00001)
end
sample(10000,.12)
host.step(10)
sample(10000,.24)
host.step(10)
sample(5000,.30)
host.step(5)
host.command(row(4))
host.command(row(5))
assert(nodes.bed.active and nodes["bed-2"].active and nodes.bed.loop and nodes["bed-2"].loop)
assert(nodes.bed.volume==.7*.4 and nodes["bed-2"].volume==.7*.2)
audio.bus("ambient",25)
assert(nodes.bed.gain==.25 and nodes["bed-2"].gain==.25)
host.command(row(2))
sample(1500,0)
host.step(1)
assert(score.count==1)
host.step(.5)
assert(score.count==2 and score.startOffsetSeconds==0)
sample(5000,.30)
host.command(row(3))
sample(2000,0)
host.stop()
assert(not score.active and not nodes.bed.active and not nodes["bed-2"].active)
host=play(true)
host.command(row(6))
assert(score.asset=="opening" and score.loop and score.count==3)
host.command(row(1))
host.stop()
host.step(3)
assert(score.count==3 and not score.active)
host=play(false)
host.command(row(1),true)
host.command(row(2),true)
host.command(row(5),true)
assert(not score.active)
host.resume()
assert(score.active and score.count==4 and score.startOffsetSeconds==0 and nodes["bed-2"].active)
host.stop()
host=play(false)
host.command(row(7))
assert(track==3 and not score.active)
host.stop()
host=play(false)
host.command(row(1))
host.step(5)
host.command(row(8))
sample(10000,.03)
host.step(10)
sample(10000,0)
host.stop()

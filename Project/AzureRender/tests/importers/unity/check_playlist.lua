local previous
local node={gainFadeMs=25,volume=.44}
function node:get(_,key)return self[key]end
function node:set(_,key,value)
    if key=="loop" and value~=self.loop then self.playing=false end
    self[key]=value
end
function node:try_audio_play()
    self.playing=true
    previous={self.asset,self.gainFadeMs,self.volume,self.loop}
    return true
end
function node:audio_stop() self.playing=false end
function node:audio_pause(on) self.playing=not on end
function node:audio_playing() return self.playing end
function node:audio_position() return 2 end
local playlist={tracks={{asset="one",seconds=10},{asset="two",seconds=20}},
    title="title",artist="artist",progress="progress",pageSize=2,
    play="play",mute="mute",loop="loop",shuffle="shuffle",next="next",previous="previous",icons={}}
datasets={canvas={music=playlist,mixer={},account=true}}
self={find=function()return node end,ui_visible=function()end,ui_text=function()end,
      ui_image=function()end,ui_class=function()end}
local saved={}
Account={profile={get=function(k)return saved[k]end,preference=function(k,v)saved[k]=v return true end}}
dofile("assets_public/importers/unity/runtime/unity_music.lua")
playlistInit()
assert(not node.playing)
playlistSuspend(true,{track=2,fadeMs=1650})
assert(node.playing and not node.loop and node.asset=="two" and saved["playlist/asset"]=="two")
assert(previous[2]==0 and previous[3]==0 and not previous[4])
assert(node.volume==.44 and node.gainFadeMs==1650)
node.playing=false
playlistOpeningStep()
assert(node.playing and node.asset=="two")
playlistSuspend(false)
assert(node.playing and not node.loop and node.gainFadeMs==25)
node.playing=false
playlistOpeningStep()
assert(not node.playing)
node.playing=true
playlistSuspend(true)
assert(not node.playing)
playlistSuspend(false)
assert(node.playing)
playlistStep(function(k)return k=="next" end)
assert(node.asset=="one" and not node.loop and saved["playlist/asset"]=="one")
playlistStep(function(k)return k=="play" end)
assert(not node.playing)
playlistSuspend(true)
playlistSuspend(false)
assert(not node.playing)

-- Exercise both production chunks in one script environment. Only engine I/O is stubbed.
local saves = {}
local function session(data, noLibrary)
    local s = {ui={}, rows={}}
    local command
    function s:ui_text(id, text) self.ui[id] = text end
    function s:ui_class(id, name, value) self.ui[id.."/"..name] = value end
    function s:ui_visible(id, value) self.ui[id.."/visible"] = value end
    function s:ui_layers(batch)
        assert(batch[1][1] == "reset" and #batch <= 320)
        self.rows = {}
        for i=2,#batch do
            local row = batch[i]
            local id = row[1] == "pose" and row[2] or row[1]
            if id=="motion" or id=="deform" or id=="particle" or id=="lightColor" then id=id..":"..row[2] end
            assert(not self.rows[id], "Repeated layer command")
            self.rows[id] = row
        end
    end
    function s:pressed(id) return id == command end
    s.audioPlays = 0
    s.clips = {}
    function s:find(id)
        assert(id == "signal-relay" or id == "last-train")
        self.clips[id] = self.clips[id] or {
            has=function(_, kind) return kind=="azure.audio-source" end,
            set=function(clip, _, field, value) clip[field] = value end,
            audio_playing=function(clip) return clip.playing end,
            try_audio_play=function(clip) s.audioPlays=s.audioPlays+1; clip.playing=true; return true end,
            audio_stop=function(clip) clip.playing=false end
        }
        return self.clips[id]
    end
    function s:try_write_save(slot, value)
        if self.deny then return false end
        saves[slot] = value
        return true
    end
    function s:read_save(slot) return saves[slot] end
    function s:load_level(path) self.path = path end
    local env = {math=math, string=string, table=table, assert=assert, error=error, ipairs=ipairs,
                 pairs=pairs, next=next, select=select, tonumber=tonumber, tostring=tostring,
                 type=type, self=s, datasets={story=data}}
    if not noLibrary then assert(load(storyLibrary,"@story.lua","t",env))() end
    assert(load(director,"@director.lua","t",env))()
    env.init()
    function s:tick(seconds, key) command=key; env.update(seconds); command=nil end
    s.env = env
    return s
end

local authored = fixture()
authored.gallery = {
    {id="platform-cg", type="cg", asset="assets:/town.png", unlock="signal"},
    {id="last-train-bgm", type="bgm", asset="assets:/last-train.wav", unlock="signal"}
}
authored.saveSlots = 4
local s = session(authored)
assert(not authored.nodes[1].speaker and not authored.nodes[1].visual and not authored.nodes[1].poses)
assert(session(authored))
s:tick(.25)
assert(s.ui["vn-speaker"]=="Nia" and s.ui["vn-text"]=="One la")
assert(s.ui["dialog/vn-theme-dusk"] and s.ui["vn-speaker/vn-color-sky"])
assert(s.rows.face[7]==2 and s.rows.coat[7]==0 and s.rows.camera[2]==12.5)
assert(s.rows.light[3]==260 and s.rows.time[2]==.25)
-- An exact seek and a 60 Hz replay must cross the same glyph and discrete keys.
local steppedData=fixture()
local tracks=steppedData.nodes[1].tracks
tracks[#tracks+1]={from={"lensWeatherFirst",false},to={"lensWeatherFirst",true},start=0,["end"]=.5}
local stepped=session(steppedData)
for i=1,15 do stepped:tick(1/60) end
assert(stepped.ui["vn-text"]==s.ui["vn-text"] and stepped.rows.time[2]==.25)
assert(stepped.rows.camera[2]==s.rows.camera[2] and stepped.rows.face[7]==s.rows.face[7])
for i=1,15 do stepped:tick(1/60) end
assert(stepped.rows.time[2]==.5 and stepped.rows.lensWeatherFirst[2])
s:tick(.45)
assert(s.rows.face[7]==1 and s.ui["vn-choice-1/visible"])
s:tick(.30)
assert(s.rows.face[7]==0 and s.rows.camera[2]==80)
s:tick(0, "vn-choice-1")
assert(s.ui["dialog/vn-theme-amber"] and not s.ui["dialog/vn-theme-dusk"])
s:tick(.3, "vn-save")
assert(s.rows.camera[2]==32 and s.rows.coat[3]==26 and s.rows.face[7]==0)
assert(s.rows.transition[2]=="dissolve" and s.rows.transition[3]==.5 and s.rows.transition[4]==.85)
local origin=s.rows.transition[7]
assert(origin[1][1]=="reset" and origin[#origin][1]=="time" and origin[#origin][2]==1)
assert(s.rows.lensWeatherFirst[2]==false and s.rows.lensRain[2]==.275)
assert(s.rows.lensRadius[2]==.8)
s:tick(.3)
assert(s.rows.face[7]==3 and s.rows.camera[2]==-16 and s.rows.lensWeatherFirst[2]==true)
assert(s.rows.lensRadius[2]==1.6)
assert(not s.rows.transition)
assert(s.ui["vn-choice-1"]=="Return" and not s.ui["vn-choice-2/visible"])
s:tick(0, "vn-load")
assert(s.rows.camera[2]==32 and s.rows.time[2]==.3 and s.ui["vn-status"]=="Loaded")
assert(s.rows.transition[3]==.5 and s.rows.transition[7][#origin][2]==1)
s:tick(.32)
s:tick(0, "vn-choice-1")
s:tick(1)
s:tick(0, "vn-choice-2")
s:tick(.5)
assert(s.rows.coat[5]==0 and s.rows.face[5]==0 and not s.ui["vn-speaker/vn-color-sky"])
assert(s.ui["vn-backlog-count"] and tonumber(s.ui["vn-backlog-count"]) >= 3)
local function contains(list, value)
    for _, item in ipairs(list or {}) do if item == value then return true end end
    return false
end
assert(saves["last-platform-v2-global"] and contains(saves["last-platform-v2-global"][4], "pan"))
assert(contains(saves["last-platform-v2-global"][5], "platform-cg") and contains(saves["last-platform-v2-global"][6], "last-train-bgm"))
s:tick(0, "vn-hide-ui")
assert(s.ui["dialog/visible"] == false)
s:tick(0, "vn-hide-ui")
assert(s.ui["dialog/visible"] == true)
s:tick(0, "vn-save-2")
assert(s.ui["vn-status"] == "Saved")
s:tick(0, "vn-save-2")
assert(s.ui["vn-status"] == "Confirm overwrite")
s:tick(0, "vn-save-confirm")
assert(s.ui["vn-status"] == "Saved")
s:tick(0, "vn-skip-read")
assert(s.ui["vn-status"] == "Skip Read enabled")
s:tick(0, "vn-fast-forward")
assert(s.rows.time[2] >= 0)
local explore = session(fixture())
explore:tick(1)
assert(#explore.rows.regions==2 and explore.rows.regions[2][1]=="inspect-beacon")
explore:tick(0, "ui-region:light-beacon")
assert(explore.rows.regions[2][1]=="inspect-beacon")
explore:tick(0, "vn-hide-ui")
assert(not explore.rows.regions)
explore:tick(0, "ui-region:inspect-beacon")
explore:tick(0, "vn-hide-ui")
assert(explore.rows.regions[2][1]=="inspect-beacon")
explore:tick(0, "ui-region:inspect-beacon")
assert(not explore.rows.regions)
local key = "last-platform-v2-auto"
assert(saves[key][4]=="quiet" and saves[key][8][1][2]==1)
explore:tick(1)
explore:tick(0,"vn-next")
explore:tick(1)
assert(explore.rows.regions[2][1]=="light-beacon")
explore:tick(0,"ui-region:light-beacon")
assert(saves[key][4]=="signal" and saves[key][8][1][2]==2 and saves[key][8][2][2])
local preview = fixture()
preview.preview = {node="pan",seconds=.25}
local p = session(preview)
p:tick(1)
p:tick(2, "vn-next")
assert(p.rows.time[2]==.25 and p.rows.face[7]==2 and p.rows.camera[2]==12.5)

local timing = fixture()
timing.nodes[3].audio[3]={entity="signal-relay", volume=.25, start=.9}
local live=session(timing)
live:tick(1)
live:tick(0, "vn-choice-1")
live:tick(.42)
assert(live.audioPlays==0 and live.rows.camera[2] < 80)
live:tick(.02)
local relay=live.clips["signal-relay"]
assert(live.audioPlays==1 and relay.volume==.42 and relay.gainFadeMs==2)
live:tick(.34)
assert(live.audioPlays==2 and live.clips["last-train"].volume==.38)
assert(math.abs(live.rows.camera[2]-9)<.00001 and live.rows.face[7]==2 and live.rows.face[3]==live.rows.coat[3])
local seek = fixture()
seek.preview = {node="signal",seconds=.78}
local held = session(seek)
held:tick(0)
assert(held.audioPlays==0 and held.rows.face[7]==live.rows.face[7])
assert(math.abs(held.rows.coat[3]-live.rows.coat[3])<.00001)
live:tick(.18)
assert(live.audioPlays==2 and relay.volume==.25 and live.rows.face[7]==3)
local layers=fixture()
local preset=layers.presets.dusk
preset[#preset+1]={"motion","coat",0,0}
preset[#preset+1]={"motion","face",1,1}
preset[#preset+1]={"lightColor",0,1,1,1,1}
preset[#preset+1]={"lightColor",1,1,1,1,1}
local tracks=layers.nodes[1].tracks
tracks[3]={from={"motion","coat",0,0},to={"motion","coat",4,8},start=0,["end"]=1}
tracks[4]={from={"lightColor",1,1,1,1,1},to={"lightColor",1,0,0,0,4},start=0,["end"]=1}
tracks[5]={from={"lensWeatherFirst",false},to={"lensWeatherFirst",true},start=0,["end"]=1}
local keyed=session(layers)
keyed:tick(.5)
assert(keyed.rows["motion:coat"][3]==2 and keyed.rows["motion:face"][3]==1)
assert(keyed.rows["lightColor:0"][3]==1 and keyed.rows["lightColor:1"][3]==.5)
assert(keyed.rows["lightColor:1"][2]==1 and keyed.rows.lensWeatherFirst[2]==false)
keyed:tick(.5)
assert(keyed.rows.lensWeatherFirst[2]==true)

local data = fixture()
data.links = {route={level="assets:/game.azurelevel",returnLevel="assets:/main.azurelevel",resume="signal"}}
local pick = data.nodes[1].choices[1]
pick.link, pick.next = "route", nil
data.nodes[1].set = {clues={op="+=",value=2}}
pick.when = {clues={op=">=",value=2}}
pick.set.clues = {op="+=",value=3}
local linked = session(data)
linked:tick(1)
linked.deny=true
linked:tick(0, "vn-choice-1")
assert(not linked.path and linked.ui["vn-choice-2/visible"] and linked.ui["vn-status"]=="Link failed")
linked.deny=false
linked:tick(0, "vn-choice-1")
assert(linked.path=="assets:/game.azurelevel")
local route, vars=linked.env.Story.arrive(data)
assert(route=="route" and vars.lit and vars.clues==5 and linked.env.Story.finish(data,route,vars))
assert(linked.path=="assets:/main.azurelevel")
local function reload()
    local copy=fixture()
    copy.links=data.links
    return session(copy)
end
local resumed=reload()
resumed:tick(1)
assert(resumed.ui["vn-choice-1"]=="Return")
local again=reload()
again:tick(1)
assert(again.ui["vn-choice-1"]=="Send signal")

-- The node update belongs to entry, including for a direct level link.
local edge = fixture()
edge.links=data.links
edge.nodes[1].choices=nil
edge.nodes[1].link="route"
edge.nodes[1].set={clues={op="+=",value=2}}
local direct=session(edge)
direct:tick(1)
direct:tick(0,"vn-next")
local id, values=direct.env.Story.arrive(edge)
assert(id=="route" and values.clues==2)

assert(not pcall(session,fixture(),true))
for _,change in ipairs({
    function(d) d.storyVersion=3 end,
    function(d) d.hotspots[1].when={lit={op=">",value=true}} end,
    function(d) d.variables.clues=9007199254740992 end,
    function(d) d.variables.clues={op="+=",value=1} end,
    function(d) d.hotspots[1].when={clues={op="<",value=1,extra=3}} end,
    function(d) d.hotspots[1].set={clues={op="-=",value=9007199254740992}} end,
    function(d) d.hotspots[1].set={clues={op=">=",value=1}} end,
    function(d) d.hotspots[1].when={clues={op=">=",value="1"}} end,
    function(d) d.hotspots[1].set={lit={op="+=",value=true}} end,
    function(d) d.chapters[1].scenes[1].nodes[1]="signal" end,
    function(d) d.nodes[1].actors[1].expression="absent" end,
    function(d) d.nodes[1].speaker="ambiguous" end,
    function(d) d.nodes[1].tracks[1].to[1]="light" end,
    function(d) d.presets.dusk[1]={"pose","face",0,0,1,1,0} end,
    function(d) d.cast.guide.expressions.talk.face=33 end,
    function(d) d.nodes[1].choices[1].link="absent" end,
    function(d) d.nodes[3].transitionEffect.kind="wipe" end,
    function(d) d.nodes[3].transitionEffect.softness=0 end,
    function(d) d.presets.dusk[1]={"time",1} end
}) do
    local bad=fixture()
    change(bad)
    assert(not pcall(session,bad),"Malformed Story v2 accepted")
end

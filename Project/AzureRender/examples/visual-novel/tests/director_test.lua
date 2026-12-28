-- Fixture host provides only the globals exported by the production Lua sandbox.
local function session(story)
    local ui,visible,events,frames,keys,sound = {},{},{},{},{},{}
    local source={playing=false}
    function source:has(k) return k=="azure.audio-source" end
    function source:set(_,name,value) sound[name]=value end
    function source:audio_playing() return self.playing end
    function source:try_audio_play() self.playing=true; events[#events+1]="play"; return true end
    function source:audio_stop() self.playing=false; events[#events+1]="stop" end
    local self={}
    function self:find(id) if id=="tone" then return source end end
    function self:ui_text(id,t) ui[id]=t end
    function self:ui_visible(id,v) visible[id]=v end
    function self:ui_class(id,cls,v) ui[id.."-"..cls]=v end
    function self:ui_layers(rows)
        assert(rows[1][1]=="reset")
        frames[#frames+1]=rows
    end
    function self:read_save(slot) if slot and slot ~= "visual-novel" then return nil end; return store end
    function self:try_write_save(slot,v) if denySave then return false end; if not slot or slot == "visual-novel" then store=v end; return true end
    function self:pressed(id) if keys[id] then keys[id]=nil;return true end;return false end
    local env={math=math,string=string,table=table,assert=assert,error=error,ipairs=ipairs,pairs=pairs,next=next,
               select=select,tonumber=tonumber,tostring=tostring,type=type,self=self,datasets={story=story}}
    assert(load(director,"@director.lua","t",env))()
    env.init()
    local function tick(dt,key) if key then keys[key]=true end;env.update(dt) end
    return {ui=ui,visible=visible,events=events,frames=frames,sound=sound,tick=tick,env=env,source=source}
end

local function row(s,key)
    for _,v in ipairs(s.frames[#s.frames]) do if v[1]==key then return v end end
    error("Unknown sampled row: "..key)
end

local s=session(fixture)
s.tick(0)
assert(s.ui["vn-speaker"]=="仪表" and s.ui["vn-text"]=="")
assert(s.source.playing and s.sound.gainFadeMs==750 and s.sound.volume==.4)
s.tick(.25)
assert(row(s,"pose")[7]==3 and row(s,"camera")[2]==.5)
s.tick(.5)
assert(row(s,"pose")[7]==1 and s.ui["vn-text"]=="信")
s.tick(.75)
assert(s.ui["vn-text"]=="信号🙂")
s.tick(0,"vn-next")
assert(s.ui["vn-text"]=="信号🙂A" and row(s,"pose")[7]==2)
s.tick(0,"vn-next")
assert(s.sound.volume==0 and s.source.playing and row(s,"camera")[2]==3)
s.tick(.5)
assert(math.abs(row(s,"exposure")[2])<1e-6 and math.abs(row(s,"camera")[2]-3.5)<1e-6)
assert(s.visible["vn-choice-1"] and s.visible["vn-choice-2"])
s.tick(0,"vn-save")
assert(s.ui["vn-status"]=="Saved" and store[4]=="switch")
s.tick(.25)
assert(not s.source.playing)
s.tick(0,"vn-choice-1")
s.tick(0,"vn-save")
assert(store[4]=="done" and store[8][1][2]==true)
s.tick(1,"vn-next")
assert(s.ui["vn-text"]=="" and s.source.playing)
s.tick(0,"vn-load")
assert(s.ui["vn-status"]=="Loaded" and s.ui["vn-speaker"]=="")
s.tick(0,"vn-auto")
s.tick(5)
assert(s.ui["vn-auto-active"]==false) -- A final node stops auto without restarting.
s.tick(0,"vn-next")
s.tick(0,"vn-auto")
s.tick(4)
assert(s.ui["vn-speaker"]=="仪表" and row(s,"camera")[2]==8)
s.tick(6)
assert(s.visible["vn-choice-1"] and s.visible["vn-choice-2"]) -- Auto waits for a decision.
denySave=true
s.tick(0,"vn-save")
assert(s.ui["vn-status"]=="Save failed")
denySave=false
local reopened=session(fixture)
reopened.tick(0)
assert(reopened.ui["vn-speaker"]=="仪表" and reopened.ui["vn-text"]=="")
reopened.tick(0,"vn-load")
assert(reopened.ui["vn-status"]=="Loaded" and reopened.ui["vn-speaker"]=="")
store={1,"different"}
reopened.tick(0,"vn-load")
assert(reopened.ui["vn-status"]=="No compatible save" and reopened.ui["vn-speaker"]=="")
reopened.env.preview_node("panel",.75)
assert(row(reopened,"pose")[7]==1 and row(reopened,"camera")[2]==1.5 and reopened.ui["vn-text"]=="信")
local frames=#reopened.frames
reopened.tick(2)
assert(#reopened.frames==frames)
local other={id="caption",revision=1,start="card",presets={flat={{"zoom",1.2}}},
             nodes={{id="card",preset="flat",speaker="",text="OK",duration=1}},preview={node="card",seconds=.5}}
local preview=session(other)
preview.tick(0)
assert(preview.ui["vn-text"]=="OK" and row(preview,"zoom")[2]==1.2 and #preview.events==0)

-- Host observations only. No native rendering, animation sampling or audio decoding.
local store,visible,text,classes,values,sources={},{},{},{},{},{}
local time,pressed=0,false
local Node={}
function Node:find(key)
    assert(data[key],"bad node "..tostring(key))
    return setmetatable({id=key},{__index=Node})
end
self=Node:find(owner)
function Node:get(k,name)
    local group=assert(data[self.id][k],self.id.." missing "..k)
    local v=group[name]
    if name=="state" then return v or "" end
    if k=="azure.audio-mix" and v==nil then v=({pitch=1,lowPassHz=0,highPassHz=0})[name] end
    assert(v~=nil,k.."."..name)
    return v
end
function Node:set(k,name,v)
    local g=assert(data[self.id][k],self.id.." missing "..k)
    assert(v~=nil,k.."."..name)
    g[name]=v
end
function Node:read_save(slot) return store[slot] end
function Node:try_write_save(slot,payload) store[slot]=payload return true end
function Node:try_audio_play()
    local source=data[self.id]["azure.audio-source"]
    local duration=assert(clips[source.asset],source.asset)
    sources[self.id]={asset=source.asset,stamp=time,duration=duration,loop=source.loop}
    return true
end
function Node:audio_playing()
    local s=sources[self.id]
    return s and not s.paused and (s.loop or time-s.stamp<s.duration) or false
end
function Node:audio_position() local s=sources[self.id] return s and time-s.stamp or 0 end
function Node:audio_pause(p) if sources[self.id] then sources[self.id].paused=p end end
function Node:audio_stop() sources[self.id]=nil end
function Node:audio_envelope() return self:audio_playing() and .4 or 0 end
function Node:set_animation_parameters(rows) return true end
function Node:set_linked_animation_parameters(nodes,rows) return true end
function Node:set_animation_parameter(k,v) return true end
function Node:take_animation_events() return {} end
function Node:local_datetime() return arrivalClock or "20261228091200" end
function Node:ui_value(k) return values[k] or "" end
function Node:ui_set_value(k,v) values[k]=v end
function Node:ui_visible(k,v) visible[k]=v end
function Node:ui_text(k,v) text[k]=v end
function Node:ui_class(k,name,v) classes[k.."/"..name]=v end
function Node:ui_reset_scroll(k) end
function Node:ui_image(k,uri) end
function Node:pressed(k) return pressed==k end

-- INSERT MOUNTED SOURCES

-- Fixed-step observations exercise the full mounted controller in one session.
local view=datasets.canvas
local plan=view.novel
local prefix=plan.stage.id.."-"
local config=plan.directions.room.tutorial
local book
for _,row in ipairs(datasets.master.chapters)do
    if row.id==config.chapter then book=row end
end
assert(book and not Account.profile)
local preview,spoken=nil,{}
for _,row in ipairs(book.rows)do
    if row.op=="ChangeWindowView" and not preview then preview=row.args[1] end
    if row.op=="Text" then spoken[#spoken+1]=row.text end
end
local sky=data[view.skyViews.selector]["azure.lighting-selector"]
local base=sky.index
local index=assert(view.skyViews.targets[preview])
assert(index~=base)
local audio=view.mixer.channels
local tune=view.music.tracks[config.track].asset
local track=audio.music
local function source(id,key)
    return sources[id] and sources[id].asset==key
end
local function screen(name,field)
    return data[owner]["azure.screen-"..name][field]
end
local function clear()
    assert(screen("blackout","ratio")==0 and screen("blur","weight")==0)
    assert(screen("noise","opacity")==0 and screen("chromatic","ratio")==0)
end
if saved then
    -- This is a new VM. Read the native checkpoint through the same profile service.
    store[view.account.slot]=saved
    for f=1,12 do
        time=f*.25
        update(.25)
        assert(not source(audio.voice,datasets.master.voices[spoken[1]]))
        if source(audio.voice,datasets.master.voices[spoken[2]]) then
            clear()
            assert(visible[plan.stage.id] and visible[prefix.."card"])
            assert(sky.index==index and source(track,tune))
            assert(text[prefix.."text"]==datasets.master.text[spoken[2]][view.locale])
            assert(not Account.profile.seen(book.id))
            return string.format('{"frame":%d,"line":2,"index":%d}',f,sky.index)
        end
    end
    error("Checkpoint did not resume on the expected line")
end
local switching={}
for _,i in ipairs(plan.stage.items)do switching[i.op]=i.id end
local actions={[9]=switching.auto,[13]=switching.next,[39]=switching.back,
    [77]=view.panels.hide,[81]=view.panels.hide}
local first,second,reveal,back,started
for f=1,83 do
    time=f*.25
    local key=actions[f]
    if key and key~=view.panels.hide then
        assert(visible[plan.stage.id] and visible[prefix.."card"],"inaccessible card at frame "..f)
    end
    pressed=key and "ui.click:"..key
    update(.25)
    if not first and source(audio.voice,datasets.master.voices[spoken[1]]) then first=f end
    if first and not reveal and screen("blackout","ratio")==0 then reveal=f end
    if not second and source(audio.voice,datasets.master.voices[spoken[2]]) then second=f end
    if second and not back and not visible[plan.stage.id] then back=f end
    if f==11 then
        assert(first and sky.index==index and not classes[prefix.."auto/selected"])
        assert(source(track,tune))
        started=sources[track].stamp
    elseif f==37 then
        clear()
        assert(second and sky.index==index and visible[plan.stage.id] and visible[prefix.."card"])
        assert(text[prefix.."text"]==datasets.master.text[spoken[2]][view.locale])
        assert(source(track,tune) and sources[track].stamp==started)
    elseif f==75 or f==79 or f==83 then
        clear()
        assert(not visible["flow-canvas"] and not visible[plan.stage.id])
        for _,menu in ipairs(view.menus) do assert(not visible[menu.id]) end
        assert(back and sky.index==base and not sources[audio.voice] and not sources[audio.stage])
        for _,id in ipairs(view.panels.groups)do
            assert((classes[id.."/hud-concealed"]==true)==(f==79))
        end
        for _,id in ipairs(plan.cover)do assert(not classes[id.."/modal-covered"])end
        assert(source(track,tune) and sources[track].stamp==started)
    end
end
-- A newly available chapter can move an idle character into the invitation phase.
-- Accept that phase only when the mounted controls and the chapter service agree.
local offer=0
if view.actor.phases and view.actor.phases.invite then
    local inviting=Account.actor.phase()=="invite"
    assert(inviting==(classes[view.actor.trigger.."/invite"]==true))
    if inviting then
        assert(Dialogue.invitation("tap"))
        local chapter=assert(Dialogue.nextStory())
        for i,item in ipairs(datasets.master.chapters) do
            if item.id==chapter.id then assert(offer==0) offer=i end
        end
        assert(offer>0)
    end
end
return string.format('{"first":%d,"second":%d,"clear":%d,"back":%d,"preview":%d,"base":%d,"groups":%d,"offer":%d}',
    first,second,reveal,back,index,base,#view.panels.groups,offer)

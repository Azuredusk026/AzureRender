-- All times, selections and saves in this harness belong to a private test host.
local view,master=datasets.canvas,datasets.master
local cfg=master.episodes.calendar
local profile=view.account.slot
local function click(id)
    time=time+.2
    pressed=id and "ui.click:"..id
    update(.2)
end
local function payload(value)
    if type(value)=="table" then
        local result={}
        for i,v in ipairs(value) do result[i]=payload(v) end
        return "["..table.concat(result,",").."]"
    end
    if type(value)=="string" then
        assert(not value:find('[%c"\\]'))
        return '"'..value..'"'
    end
    assert(type(value)=="number" or type(value)=="boolean")
    return tostring(value)
end
local function display(id)
    local value=text[id]
    assert(value and value:find("%S") and not value:find("ui_") and not value:find("□"),id)
    return value
end
local first=cfg.anniversary.reference
local stamp=case.stamp
function Node:local_datetime()return stamp end
if case.save then store[profile]=case.save end
local seed=Progress.open(self,profile,master.economy)
assert(not seed.blocked)
if not case.save then
    assert(seed.complete(cfg.tutorial) and seed.saveStory({["login/stamp"]=first.."0101080000"}))
    for i=1,case.after do assert(seed.complete(master.chapters[master.episodes.main[i]].id)) end
    for _,field in ipairs(view.preferences.fields) do
        if field.change=="locale" then assert(seed.preference(field.id,case.language)) end
    end
end
local body=data[view.actor.node]["azure.animator"]
body.state=view.actor.phases.rest.state
datasets.flow=nil
click()
local events=Account.profile.episodes.calendar
assert(view.locale==case.language and events)
if case.form then
    assert(not events.active() and not events.birthday())
    local menu,parent
    for _,row in ipairs(view.menus) do if row.form=="birthday" then menu=row end end
    for _,row in ipairs(view.menus) do
        for _,item in ipairs(row.items) do
            if item.op=="menu" and item.value==menu.id then
                assert(menu.trigger==item.id)
                parent=row
            end
        end
    end
    click(parent.trigger)
    assert(visible[parent.id])
    click(menu.trigger)
    local k=menu.id.."-"
    assert(visible[menu.id] and not visible[parent.id] and visible[k.."fields"])
    local monthsFirst=display(k.."label1")==Account.text(menu.messages.month)
    local month,day=cfg.anniversary.leap:sub(1,2),cfg.anniversary.leap:sub(3)
    values[k.."first"]=monthsFirst and month or day
    values[k.."second"]=monthsFirst and day or month
    click(k.."review")
    assert(not events.birthday() and visible[k.."save"] and not visible[k.."fields"])
    local prompt=display(k.."body")
    assert(prompt:find(day,1,true) and not prompt:find("{",1,true))
    click(k.."edit")
    assert(visible[k.."fields"] and not events.birthday())
    click(k.."review")
    click(k.."save")
    assert(events.birthday()==cfg.anniversary.leap and not visible[k.."save"] and not visible[k.."fields"])
    assert(not events.register(1,1))
    return payload(store[profile])
end
local expected=master.chapters[case.index]
if case.mode=="timer" then
    assert(not Dialogue.active())
    stamp=cfg.countdown.begin
    click()
    assert(not Dialogue.active())
    body.state=view.actor.stage.state
    click()
else
    assert(events.active().index==case.index and events.offer(case.mode)==expected)
    if case.save then assert(events.birthday()==cfg.anniversary.leap) end
    if case.mode=="tap" then
        assert(Dialogue.nextStory()==expected and Account.actor.phase()=="invite")
        body.state=view.actor.phases.invite.state
        click()
        assert(visible[view.guide.id])
        click(view.actor.trigger)
    else
        Dialogue.arrive()
    end
end
local stage=view.novel.stage.id
assert(Dialogue.active() and visible[stage] and classes[stage.."-auto/selected"])
local count,observed=0,{}
for _,row in ipairs(expected.rows) do if row.op=="Text" then count=count+1 end end
local previous=nil
for i=1,2000 do
    local source=sources[view.mixer.channels.voice]
    if source and source~=previous then
        previous=source
        observed[#observed+1]={asset=source.asset,caption=display(stage.."-text")}
    end
    if not Dialogue.active() then break end
    click()
end
assert(not Dialogue.active() and not visible[stage] and #observed==count,expected.id.."/"..#observed)
local index=0
for _,row in ipairs(expected.rows) do
    if row.op=="Text" then
        index=index+1
        assert(observed[index].asset==master.voices[row.text],expected.id.."/voice"..index)
        assert(observed[index].caption==Account.text(row.text),expected.id.."/text"..index)
    end
end
local user=Progress.open(self,profile,master.economy)
assert(not user.blocked and user.seen(expected.id) and not user.story("route/"..expected.id))
assert(not events.offer(case.mode) and user.get("profile/birthday")==Account.profile.get("profile/birthday"))
return string.format('{"lines":%d,"recorded":true,"auto":true}',count)

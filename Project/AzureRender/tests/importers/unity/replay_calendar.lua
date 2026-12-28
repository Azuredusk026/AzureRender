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
local parameters={}
function Node:set_animation_parameter(key,kind,value)
    if self.id==view.actor.node and kind=="float" then parameters[key]=value end
    return true
end
local function position(slot)
    for _,layer in ipairs(view.equipment.layers) do
        if layer.node==view.actor.node and layer.axes[1]==slot then
            assert(#layer.axes==1)
            return math.floor(assert(parameters[layer.parameter],layer.parameter)*layer.sizes[1])
        end
    end
    error("No recording for slot "..slot)
end
local function propCheck(active,enabled)
    for _,prop in pairs(view.equipment.props) do
        if prop.calendar then
            local show=enabled and active and prop.calendar.key==active.key or false
            assert(position(prop.slot)==(show and 1 or 0),prop.calendar.key)
            for _,key in ipairs(prop.static) do
                assert(data[key]["azure.renderable"].visible==show,key)
            end
        end
    end
end
local function transitions(event)
    local gear=Account.gear
    local hat,room
    for role,axis in pairs(view.equipment.props) do
        if axis.calendar and axis.calendar.key==event.key then room=axis end
        if axis.active then hat={role=role,axis=axis} end
    end
    if not room then return end
    local swap=room.swap
    local key=swap and swap.skin or room.preview
    local slot,temporary
    for _,group in ipairs(view.equipment.groups) do
        for i,name in ipairs(group.keys) do
            if name==key then slot,temporary=group.slot,i end
        end
    end
    local prior=gear.active(assert(slot))
    local saved=Account.profile.selected(slot)
    assert(position(slot)==temporary and prior~=key)
    gear.enter({id="other",type="unrelated"})
    propCheck(event,false)
    assert(position(slot)~=temporary)
    assert(gear.costume(hat.role,hat.axis.active))
    assert(position(hat.axis.slot)==1 and position(room.slot)==0)
    gear.restore()
    assert(position(hat.axis.slot)==0 and position(slot)==temporary)
    assert(Account.profile.selected(slot)==saved and gear.active(slot)==prior)
    propCheck(event,true)
end
local body=data[view.actor.node]["azure.animator"]
body.state=view.actor.phases.rest.state
datasets.flow=nil
click()
local events=Account.profile.episodes.calendar
assert(view.locale==case.language and events)
propCheck(events.active(),true)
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
    transitions(events.active())
    if case.mode=="tap" then
        assert(Dialogue.nextStory()==expected and Account.actor.phase()=="invite")
        body.state=view.actor.phases.invite.state
        click()
        assert(visible[view.guide.id])
        for _,axis in pairs(view.equipment.props) do
            if axis.loop and axis.calendar.key==events.active().key then
                local lens=data[axis.loop.node]["azure.material-emission"]
                assert(lens.gain>0 and lens.gain<=1)
            end
        end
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
propCheck(events.active(),true)
for _,axis in pairs(view.equipment.props) do
    if axis.loop then assert(data[axis.loop.node]["azure.material-emission"].gain==0) end
end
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

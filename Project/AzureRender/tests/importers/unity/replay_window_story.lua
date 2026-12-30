-- Start after the main story. Use UI inputs for all selections and chapter interactions.
-- The progression control earns its own budget. Catalog access alone must not create purchases.
local view,master=datasets.canvas,datasets.master
local plan=view.novel
local open=view.account.catalogAccess=="all"
local prefix=plan.stage.id.."-"
local speaker=view.mixer.channels.voice
local sky=data[view.skyViews.selector]["azure.lighting-selector"]
local env,buttons,menu={},{}
for _,item in ipairs(master.environments) do env[item.key]=item end
for _,panel in ipairs(view.menus) do if panel.form=="environment" then menu=panel end end
for _,item in ipairs(plan.stage.items) do buttons[item.op]=item.id end
local function click(id)
    time=time+.25
    pressed=id and "ui.click:"..id
    update(.25)
end
local function item(op,value)
    for _,row in ipairs(menu.items) do
        if row.op==op and row.value==value then click(row.id) return end
    end
    error("No environment control for "..op)
end
local function checkCaption(id)
    local value=text[id]
    assert(value and value:find("%S") and not value:find("ui_") and not value:find("□"),id)
    return value
end
local function verified(slot)
    local fresh=Progress.open(self,view.account.slot,master.economy)
    assert(not fresh.blocked and fresh.get("presentation/window")==slot)
    return fresh
end
local price,chosen,total=0,nil,0
local seed=Progress.open(self,view.account.slot,master.economy)
for _,i in ipairs(master.episodes.main) do assert(seed.complete(master.chapters[i].id)) end
for _,i in ipairs(plan.signals.entry) do assert(seed.complete(master.chapters[i].id)) end
if not open then
    for key in pairs(plan.windowStories) do price=price+env[key].access.price end
end
for _,field in ipairs(view.preferences.fields) do
    if field.change=="locale" then assert(seed.preference(field.id,language)) end
end
for n=1,336 do
    if seed.points()>=price then break end
    local date=string.format("2024%02d%02d",(n-1)//28+1,(n-1)%28+1)
    assert(seed.tick(date,master.economy.points.hours*3600) and seed.settle())
end
assert(open and seed.points()==0 or not open and price>0 and seed.points()>=price)
-- Use the direct entry's normal input mode after initializing the same libraries.
datasets.flow=nil
click()
assert(view.locale==language and (Account.profile.fullAccess==true)==open)
assert((Dialogue.sceneryOffer()~=nil)==open)
local initial=Account.profile.points()
click(menu.trigger)
assert(visible[menu.id])
item("catalog","windows")
for index,row in ipairs(menu.rows) do
    local list=plan.windowStories[row.key]
    if list then
        while menu.page<(index-1)//12+1 do item("page",1) end
        item("select",(index-1)%12+1)
        assert(menu.choice==row and Account.profile.permitted("environments",row)==open)
        if not open then item("accept",1) end
        assert(Account.profile.permitted("environments",row))
        -- Reopen the underlying wallet without the catalog policy.
        assert(verified(row.key).permitted("environments",row)==(not open))
        local book=master.chapters[list[1]]
        assert(Dialogue.sceneryOffer(row.key)==book)
        if not open then
            local notice=checkCaption(menu.id.."-detail")
            assert(notice:find(Account.text(book.title),1,true))
        end
        chosen,total=row.key,total+1
    end
end
assert(chosen and Account.profile.points()==initial-price)
click(menu.trigger)
assert(not visible[menu.id] and sky.index==view.skyViews.targets[chosen])
local lines,restored,finished=0,0,0
for _,i in ipairs(plan.signals.scenery) do
    local book=master.chapters[i]
    local key=book.args[1]
    assert(Dialogue.nextStory()==book and not Account.profile.seen(book.id))
    if view.guide then
        local body=data[view.actor.node]["azure.animator"]
        body.state=view.actor.phases.rest.state
        click()
        assert(Account.actor.phase()=="invite" and not visible[view.guide.id])
        body.state=view.actor.phases.invite.state
        click()
        assert(visible[view.guide.id] and classes[view.actor.trigger.."/invite"])
        click(view.panels.hide)
        assert(classes[view.guide.id.."/hud-concealed"])
        click(view.panels.hide)
        assert(not classes[view.guide.id.."/hud-concealed"])
    end
    click(view.actor.trigger)
    if view.guide then assert(not visible[view.guide.id]) end
    local first=true
    local function stage(row)
        for _=1,200 do
            if visible[prefix.."card"] and visible[prefix.."replay"] then break end
            click()
        end
        assert(Dialogue.active() and visible[plan.stage.id] and visible[prefix.."card"],book.id)
        assert(sky.index==view.skyViews.targets[key])
        local expected=assert(master.text[row.text][language])
        assert(expected~="" and checkCaption(prefix.."text")==expected:gsub("\\n","\n"))
        assert(sources[speaker] and sources[speaker].asset==master.voices[row.text])
    end
    for _,row in ipairs(book.rows) do
        if row.op=="Text" then
            stage(row)
            lines=lines+1
            if first then
                first=false
                click(buttons.back)
                local fresh=verified(chosen)
                assert(not fresh.seen(book.id) and fresh.story("route/"..book.id))
                assert(not Dialogue.active() and not sources[speaker] and sky.index==view.skyViews.targets[chosen])
                click(view.actor.trigger)
                stage(row)
                restored=restored+1
            end
            click(buttons.next)
        end
    end
    local fresh=verified(chosen)
    assert(fresh.seen(book.id) and not fresh.story("route/"..book.id))
    assert(not Dialogue.active() and not sources[speaker] and sky.index==view.skyViews.targets[chosen])
    finished=finished+1
end
assert(not Dialogue.sceneryOffer() and not Dialogue.nextStory() and Account.profile.points()==initial-price)
return string.format('{"selected":%d,"purchases":%d,"debited":%d,"finished":%d,"restored":%d,"voices":%d}',
    total,open and 0 or total,price,finished,restored,lines)

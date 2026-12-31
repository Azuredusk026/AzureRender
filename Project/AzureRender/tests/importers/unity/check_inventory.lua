-- Small arbitrary catalog. The scene may expose more rows than the visible page.
dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
local saved={}
self={}
function self:read_save(k) return saved[k] end
local writes,blocked=0,false
function self:try_write_save(k,v)
    if blocked then return false end
    writes=writes+1
    saved[k]=v
    return true
end
local text,selected={},{}
function self:ui_text(k,s) text[k]=s end
function self:ui_class(k,c,v) selected[k..c]=v end
function self:ui_image(k,s) assert(type(s)=="string") end
function self:ui_visible() end
local profile=Progress.open(self,"items",{thresholds={1,200},after=3000,
    xp={minutes=1,award=1,hours=12},points={minutes=1,award=30,hours=12}})
local active,volume={},100
Account={profile=profile,text=function(s) return s or "" end,audio={
    level=function(k,n) if n then volume=n end return volume end,
    active=function(k) return active[k] end,
    toggle=function(k) active[k]=not active[k] return true end,cue=function() end}}
local env,icons={},{}
for i=1,14 do
    env[i]={key="area"..i,label="label"..i,loop="stream"..i,order=i,access={kind="free"}}
    icons["area"..i]="assets:/icon"..i
end
env[1].access={kind="purchase",price=30}
env[2].access={kind="story",chapter="opening"}
datasets={master={environments=env,chapters={{id="opening",title="Chapter",subtitle="I"}}},canvas={
    inventory={periods={},environments=icons,messages={buy="buy",off="off",on="on",locked="locked",failure="failed",
        points="pts",unavailable="pending",insufficient="low",select="choose"}}}}
dofile("assets_public/importers/unity/runtime/unity_inventory.lua")
local menu={id="zone"}
local function click(op,n) Account.environment(menu,op and {op=op,value=n}) end
click()
click("catalog","sound")
assert(text["zone-page"]=="1 / 2")
click("select",1)
click("accept",1)
assert(not active.stream1 and profile.points()==0)
profile.tick("20261228",60)
assert(profile.settle())
click("accept",1)
assert(profile.permitted("environments",env[1]) and profile.points()==0 and not active.stream1)
click("select",1)
assert(active.stream1)
click("delta",-1)
assert(volume==90)
click("select",2)
assert(not active.stream2 and text["zone-detail"]:match("Chapter"))
profile.complete("opening")
click("select",2)
assert(active.stream1 and active.stream2)
click("page",1)
click("select",2)
assert(active.stream14 and text["zone-page"]=="2 / 2")
click("select",2)
assert(not active.stream14 and active.stream1)

-- Generated wardrobe uses the same access service, without granting a locked preview.
dofile("assets_public/importers/unity/runtime/runtime_equipment.lua")
local skins={
    {id=31,key="basic",model=30,slot=9,access={kind="free"}},
    {id=32,key="paid",model=30,slot=9,access={kind="purchase",price=30}},
    {id=33,key="late",model=31,slot=9,access={kind="story",chapter="epilogue"}}
}
local master=datasets.master
master.skins=skins
master.slots={{id=9,label="Equipment"}}
local inv=datasets.canvas.inventory
inv.skins={basic="A",paid="B",late="C"}
inv.messages.apply="Equip"
inv.messages.shop="Shop"
inv.messages.selectEquipment="Choose"
inv.messages.remove="Remove"
Account.gear=Equipment.bind({groups={{slot=9,initial=3,keys={"basic","paid","late"},optional=true,
    static={},nodes={{},{},{}}}},layers={}},master,profile,function() end)
local shop={id="shop"}
Account.equipment(shop)
assert(text["shop-choice-1-name"]=="Equipment")
local function action(op,v) Account.equipment(shop,{op=op,value=v}) end
action("select",1)
action("select",1)
assert(Account.gear.active(9)=="basic" and profile.selected(9)=="basic")
action("select",3)
assert(text["shop-accept"]=="locked" and Account.gear.active(9)=="basic")
assert(profile.tick("20261221",120) and profile.settle())
local before=profile.points()
action("select",2)
assert(Account.gear.active(9)=="basic" and profile.points()==before)
local transactions=writes
blocked=true
action("accept",1)
assert(Account.gear.active(9)=="basic" and profile.selected(9)=="basic" and not profile.permitted("skins",skins[2]))
assert(text["shop-detail"]:match("failed") and profile.points()==before)
blocked=false
action("accept",1)
assert(Account.gear.active(9)=="paid" and profile.points()==before-30)
assert(writes==transactions+1 and profile.selected(9)=="paid")
action("accept",1)
assert(profile.points()==before-30)
action("remove",1)
assert(Account.gear.active(9)=="")
action("back",1)
assert(text["shop-choice-1-name"]=="Equipment")

master.chapters[2]={id="unnamed",title="0",subtitle="0",episode=7}
datasets.canvas.novel={shelves={aside={title="Meeting",chapters={2}}}}
local _,hint=Inventory.action("skins",{key="story-gift",access={kind="story",chapter="unnamed"}})
assert(hint=="Meeting  7" and not hint:find("0  0"))

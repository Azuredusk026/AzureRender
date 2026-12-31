-- Use an unrelated pair of views so catalog order is independent of shop order.
dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
dofile("assets_public/importers/unity/runtime/runtime_episodes.lua")
local log,card={},{}
self={}
function self:read_save(slot) return log[slot] end
function self:try_write_save(slot,payload) log[slot]=payload return true end
function self:ui_visible() end
function self:ui_class() end
function self:ui_reset_scroll() end
function self:ui_image() end
function self:ui_text(id,value) card[id]=value end
function self:local_datetime() return "20250119090000" end
local function side(id,ref)
    return {id=id,content="PurchaseEnvironment",title=id,args={ref},
        rows={{op="ChangeWindowView",args={ref,"1"}},{op="Text",text=id},{op="Text",text="last"}}}
end
local function item(key)
    return {key=key,label=key,access={kind="purchase",price=10},window=true}
end
local guide={id="panel",items={{id="next",op="next"},{id="back",op="back"}}}
local cfg={stage=guide,order={},messages={},cover={},conditionItems={},
    signals={scenery={1,3}},windowStories={a={3},b={1}}}
local data={environments={item("a"),item("b")},text={B=true,A=true,S=true,last=true},
    chapters={side("B","b"),{id="S",title="S",level=4,rows={{op="Text",text="S"}}},side("A","a")},
    economy={thresholds={1,50,50},after=120,xp={minutes=1,award=1,hours=12},points={minutes=1,award=10,hours=12}},
    episodes={main={2},gate={episode=9,level=2,accumulated=60,countup=60},layout={choices={}}}}
datasets={master=data,canvas={novel=cfg,actor={trigger="tap"},inventory={periods={},environments={a="a",b="b"},
    messages={points="PTS",buy="buy",select="choose",picture="image",off="off",on="on",success="unlocked"}}}}
local preview,selected,spoken
Account={text=function(s)return s end,actor={pose=function()end,release=function()end,express=function()end},
    gear={restore=function()end},audio={cue=function()end,say=function(key) spoken=key return true end,
    stop=function(k) if k=="voice" then spoken=nil end end,playing=function()return false end},
    scenery={preview=function(key) preview=key end,restore=function() preview=nil end,
        select=function(row,_,buy)
            assert(buy and Account.profile.purchase("environments",row))
            selected=row.key
            return true
        end,current=function() return selected end}}
local function restart()
    local p=Progress.open(self,"test",data.economy)
    p.episodes=Episodes.open(data,p)
    Account.profile=p
    dofile("assets_public/importers/unity/runtime/unity_inventory.lua")
    dofile("assets_public/importers/unity/runtime/unity_dialogue.lua")
    Dialogue.init(function() return true end)
    return p
end
local p=restart()
assert(not Dialogue.interact("tap"))
assert(p.tick("20250119",120) and p.settle())
local menu={id="shop"}
Account.environment(menu,{op="catalog",value="windows"})
for i=1,2 do
    Account.environment(menu,{op="select",value=i})
    Account.environment(menu,{op="accept"})
    assert(card["shop-detail"]:find(i==1 and "unlocked   A" or "unlocked   B",1,true))
end
assert(p.points()==0 and selected=="b")
assert(not Dialogue.interact("tapWork") and not Dialogue.interact("tapBreak"))
assert(Dialogue.interact("tap") and preview=="b" and spoken=="B")
local function press(button)
    Dialogue.step(.1,function(k) return k==button end)
end
press("next")
press("back")
assert(not Dialogue.active() and not preview and not p.seen("B"))
p=restart()
assert(Dialogue.interact("tap") and preview=="b" and spoken=="last")
press("next")
assert(p.seen("B") and not Dialogue.sceneryOffer("b") and not preview)
-- An active series or either interruption state suppresses a new window offer.
local sequence=p.episodes
sequence.special={active=function()return true end}
assert(not Dialogue.sceneryOffer())
sequence.special=nil
for _,index in ipairs({1,2}) do
    cfg.directions={room={warning=index,lost=3-index}}
    assert(not Dialogue.sceneryOffer())
end
cfg.directions=nil
assert(p.tick("20250120",7200) and p.settle())
assert(Dialogue.interact("tap") and spoken=="S" and not preview)
press("next")
assert(Dialogue.interact("tap") and spoken=="A" and preview=="a")
press("next")
press("next")
assert(not Dialogue.interact("tap") and p.seen("S") and p.seen("A") and not preview and selected=="b")

local seen,sprite,active={},nil,nil
datasets.canvas.guide={id="hint",image="img",normal="regular",special="guest",delay=.2,fadeFrames=2,
    loops={normal={duration=1,rate=2,frames=2,steps={{0,"a","start"},{1,"b","second"}}},
           special={duration=1,rate=2,frames=2,steps={{0,"c","alt"}}}}}
Account.actor.inviting=function()return true end
Account.actor.ease=function(t)return t end
function self:ui_visible(id,value)assert(id=="hint")active=value end
function self:ui_class(id,key,value)assert(id=="hint")seen[key]=value end
function self:ui_image(id,value)assert(id=="img")sprite=value end
Dialogue.guide(true,.1)
assert(active and seen["show-0"] and sprite=="regular")
Dialogue.guide(true,.1)
assert(seen["show-1"] and not seen["show-0"] and sprite=="regular")
Dialogue.guide(true,.1)
assert(seen.a and not seen["show-1"] and sprite=="start")
Dialogue.guide(true,.55)
assert(seen.b and not seen.a and sprite=="second")
Dialogue.guide(true,.47)
assert(seen.a and not seen.b and sprite=="start")
p.episodes.special={active=function()return true end}
Dialogue.guide(true,.01)
assert(not seen.a and sprite=="guest")
Dialogue.guide(true,.4)
assert(seen.c and sprite=="alt")
Dialogue.guide(false)
assert(not active and not seen.c)

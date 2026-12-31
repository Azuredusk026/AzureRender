-- The same save can be opened by a full catalog and by a progression-based project.
dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
dofile("assets_public/importers/unity/runtime/runtime_special.lua")
local store={writes=0}
function store:read_save() return self.data end
function store:try_write_save(_,value) self.writes=self.writes+1 self.data=value return true end
local rules={thresholds={10},after=20,xp={minutes=1,award=1,hours=1},points={minutes=1,award=2,hours=1}}
local function open(access) return Progress.open(store,"sample",rules,access) end
local ware={slot=2,key="hat",access={kind="purchase",price=100}}
local view={key="lake",access={kind="story",chapter="intro"}}
local book={id="last",requires="middle",level=100,timing="Break",rows={{op="Text",text="line"}}}
local p=open("all")
assert(p.fullAccess and p.level()==1 and p.points()==0 and not p.seen("intro"))
assert(p.permitted("skins",ware) and p.permitted("environments",view))
assert(not p.permitted("skins",{access={kind="unknown"}}))
assert(Novel.allowed(book,p,{},true) and not Novel.allowed(book,p,{}))
assert(not Novel.allowed(book,p,{timing="GameStart"}))
assert(not Novel.allowed({rows={{op="End"}}},p,{},true))
assert(p.purchase("skins",ware) and store.writes==0)
assert(p.equip(ware) and store.writes==1)
assert(p.tick("20260606",60) and p.settle())
local before=store.writes
local saved=open("all")
-- The first settlement guarantees the first level-up in both policies.
assert(saved.level()==2 and saved.points()==2 and saved.total()==60 and saved.selected(2)=="hat")
assert(saved.permitted("skins",ware) and not saved.seen("last") and saved.equip(ware,true))
assert(saved.points()==2 and not saved.seen("middle"))
local limited=open()
assert(not limited.fullAccess and not limited.permitted("skins",ware) and not limited.permitted("environments",view))
assert(not Novel.allowed(book,limited,{},true) and not open("ALL").fullAccess)
assert(store.writes==before+1 and limited.points()==2 and limited.total()==60)

-- Expired series are selectable explicitly. Automatic playback stays ordered.
local g={key="festival",unlock=10,period={"20250101","20250102"},chapters={1},levels={1},thresholds={}}
local m={chapters={book},episodes={series={g},main={},cap={pause=2,resume=4}}}
local function special(profile)
    return Special.open(m,profile,{next=function()end},function()return "20260606" end)
end
assert(special(limited).reason(g)=="period")
local unlocked=special(saved)
assert(not unlocked.reason(g) and unlocked.toggle(g) and unlocked.active()==g)
assert(not saved.seen(book.id))

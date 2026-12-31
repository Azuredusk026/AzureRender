dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_episodes.lua")
dofile("assets_public/importers/unity/runtime/runtime_special.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
local now="20260101000000"
local books={}
for i=1,6 do books[i]={id="c"..i,type="Series",rows={{op="Text",text="a"}}} end
local special={key="sp",chapters={5,6},unlock=1,thresholds={15},levels={1,2},period={now,"20260102150000"}}
local master={chapters=books,episodes={main={1,2,3,4},gate={episode=4,level=5,countup=60,accumulated=3000},
    layout={slot=2,unlock="c3",choices={}},series={special},cap={pause=2,resume=4,untilEpisode=3,maximum=4}},
    economy={thresholds={1,3,5,9},after=100,xp={minutes=1,award=1,hours=12},points={minutes=1,award=2,hours=12}}}
local store={}
function store:read_save()return self.data end
function store:try_write_save(_,v) if self.fail then return false end self.data=v return true end
local function load()
    local p=Progress.open(store,"t",master.economy)
    p.episodes=Episodes.open(master,p,function()return now end)
    return p
end
local p=load()
assert(not p.episodes.special.toggle(special))
assert(p.tick("20260101",3600) and p.settle())
assert(p.level()==4 and p.xp()==0 and p.points()==120)
assert(p.complete("c1",{}))
local function current() return p.episodes.special end
store.fail=true
assert(not current().toggle(special) and not current().active())
store.fail=false
assert(current().toggle(special))
p=load()
assert(current().active()==special and p.episodes.offer()==books[5])
assert(not Novel.allowed(books[2],p,{}) and Novel.allowed(books[5],p,{}))
assert(p.complete("c5",{}) and not Novel.allowed(books[6],p,{}))
assert(p.tick("20260101",840))
store.fail=true
assert(not p.settle() and current().progress(special)==1 and p.points()==120)
store.fail=false
assert(p.settle() and p.level()==4 and p.points()==148)
local level,xp,need=current().progress(special)
assert(level==1 and xp==14 and need==15)
now="20260102150001"
assert(not current().active() and not current().toggle(special))
now="20260102150000"
assert(current().active()==special and p.tick("20260101",10000) and p.settle())
assert(current().progress(special)==2 and Novel.allowed(books[6],p,{}))
assert(p.complete("c6",{}))
p=load()
assert(not current().active() and not current().toggle(special))
now="20270101000000"
assert(Novel.allowed(books[6],p,{}))
assert(p.complete("c2",{}) and p.tick("20260101",600) and p.settle() and p.level()==4)
assert(p.complete("c3",{}) and p.tick("20260101",600) and p.settle() and p.level()==5)

-- Selecting a campaign from the UI changes its progress owner and still permits archived chapters.
store.data=nil
now="20260101000000"
p=load()
special.label="openLabel"
master.text={openLabel={en="Select The Concert"},name={en="One"}}
books[1].title="name"
local state={}
local list={id="library",shelf="series"}
local spec={rows=1,stage={id="screen"},order={"series","archive"},
    shelves={series={selectSeries=true,chapters={5}},archive={chapters={5,6}}},
    messages={locked="Locked",read="Read",normal="Main",active="Active",period="Expired",work="Work",
        replay="Replay",failure="Error"}}
datasets={master=master,canvas={novel=spec}}
self={}
function self:ui_visible() end
function self:ui_text(field,v) assert(type(v)=="string")state[field]=v end
function self:ui_class(field,key,v) state[field.."/"..key]=v end
Account={profile=p,text=function(key)return master.text[key] and master.text[key].en or key end,
    audio={cue=function(name)state.cue=name end},refresh=function()end}
dofile("assets_public/importers/unity/runtime/unity_dialogue.lua")
local function click()Account.novel(list,{op="episode",value=1})end
click()
assert(state["library-prompt"]:find("One") and not current().active())
assert(p.complete("c1",{}))
click()
assert(state.cue=="special" and state["library-episode-1/selected"] and state["library-episode-1"]:find("Active"))
click()
assert(state.cue=="cancel" and state["library-prompt"]=="Main" and not current().active())
now="20260201000000"
click()
assert(state["library-prompt"]:find("2026/01/02") and not current().active())
Account.novel(list,{op="shelf",value="archive"})
assert(state["library-episode-1/locked"] and not state["library-episode-1/selected"])

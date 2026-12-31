dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
dofile("assets_public/importers/unity/runtime/runtime_episodes.lua")
local store={}
function store:read_save()return self.data end
function store:try_write_save(k,v) if self.fail then return false end self.data=v return true end
local books={}
for i=1,4 do books[i]={id="b"..i,level=2,type="Serial",rows={{op="Text",text="x"}}} end
local master={chapters=books,economy={thresholds={1},after=10000000,
    xp={minutes=1,award=1,hours=12},points={minutes=1,award=2,hours=12}},
    episodes={main={1,2,3,4},gate={episode=3,level=2,accumulated=100,countup=60},
              layout={slot=4,unlock="b4",choices={b1="a",b2="b",b4="c"}}}}
local function load()
    local p=Progress.open(store,"user",master.economy)
    p.episodes=Episodes.open(master,p)
    return p
end
local function work(p,dt,how)
    assert(p.tick("20261201",dt) and p.settle(how))
end
local p=load()
assert(not Novel.allowed(books[1],p,{}))
work(p,60,"interval")
assert(Novel.allowed(books[1],p,{}) and not Novel.allowed(books[2],p,{}))
assert(p.episodes.next()==books[1])
store.fail=true
assert(not p.saveStory({["route/b1"]="1"},"b1") and not p.episodes.outfit(4))
store.fail=false
assert(p.saveStory({["route/b1"]="1"},"b1") and not p.seen("b1"))
p=load()
assert(p.episodes.outfit(4)=="a" and not p.episodes.outfit(3))
assert(p.complete("b1",{}))
assert(p.complete("b2",{}) and p.episodes.outfit(4)=="b")
assert(not Novel.allowed(books[3],p,{}))
local seed=store.data
work(p,59,"elapsed")
assert(not Novel.allowed(books[3],p,{}))
p=load()
work(p,40,"skipped")
assert(not Novel.allowed(books[3],p,{}))
work(p,1,"skipped")
assert(Novel.allowed(books[3],load(),{}))
for _,kind in ipairs({"interval","elapsed"}) do
    store.data=seed
    p=load()
    assert(p.tick("20261201",60))
    store.fail=true
    assert(not p.settle(kind) and not Novel.allowed(books[3],p,{}))
    store.fail=false
    assert(p.settle(kind) and Novel.allowed(books[3],p,{}))
    assert(p.complete("b3",{}) and p.complete("b4",{}))
    assert(not p.episodes.next() and p.episodes.outfit(4)=="c")
    assert(p.complete("b1",{}) and p.episodes.outfit(4)=="c")
    assert(p.unequip(4) and not p.episodes.outfit(4))
end
-- A previously read episode stays playable without opening other gaps.
store.data=seed
p=load()
assert(p.complete("b4",{}) and Novel.allowed(books[4],p,{}))
assert(p.episodes.next()==books[3] and not Novel.allowed(books[3],p,{}))

-- Canvas distinguishes a skipped work phase, a skipped break, a manual reset and a natural finish.
local function timed(useSkip,restSkip,manual)
    local interval={start="start",pause="pause",skip="skip",reset="cancel",phase="stage",time="clock"}
    datasets={canvas={locale="en",timers={elapsed={start="count"},interval=interval,
        settings={work={value=1},rest={value=1},loops={value=1}},labels={work={en="Work"},rest={en="Rest"}}},
        account={}}}
    local settlements={}
    self={ui_visible=function()end,ui_text=function()end,ui_image=function()end}
    local total=0
    Account={work=function(dt)total=total+dt end,commit=function(finish,reason)
        assert(finish)
        settlements[#settlements+1]=reason
        return #settlements>1
    end}
    dofile("assets_public/importers/unity/runtime/unity_timers.lua")
    local function click(dt,button)
        timerStep(dt,function(id)return button and id==button end,function()end)
    end
    click(0,"start")
    click(10)
    if manual then click(0,"cancel")
    else
        if useSkip then click(0,"skip") else click(50) end
        if restSkip then click(0,"skip") else click(60) end
    end
    assert(#settlements==1 and timerInteraction()~="tap")
    click(30)
    assert(#settlements==2 and settlements[1]==settlements[2] and timerInteraction()=="tap")
    assert(total==((useSkip or manual) and 10 or 60))
    return settlements[1]
end
assert(timed(false,false,false)=="interval")
assert(timed(false,true,false)=="interval")
assert(timed(true,false,false)=="skipped")
assert(timed(false,false,true)=="skipped")

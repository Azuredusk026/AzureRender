dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_journal.lua")
local saved, writable, store = {tasks={1,{{"legacy","yes"}}},notes={1,"未归档笔记"}}, true, {}
function store:read_save(k) return saved[k] end
function store:try_write_save(k,v)
    if not writable then return false end
    saved[k]=v
    return true
end
local a,b="20280228","20280229"
local function open(slot,kind) return Journal.open(store,slot,kind,6) end
local tasks=open("tasks","tasks")
assert(tasks.marked(1,b) and #tasks.on(b)==0)
assert(tasks.append("  日程一  ") and tasks.toggle(2,a))
assert(tasks.marked(2,b) and tasks.on(a)[1]=="日程一" and #tasks.on(b)==0)
writable=false
assert(not tasks.toggle(2,b) and tasks.marked(2,b))
assert(not tasks.append("invisible") and tasks.size()==2)
writable=true
assert(tasks.clear(b) and tasks.size()==0)
assert(#open("tasks","tasks").on(a)==1)
local h=open("habits","habits")
assert(h.append("stretch") and h.toggle(1,a) and not h.marked(1,b))
assert(h.toggle(1,b) and h.toggle(1,b))
assert(h.marked(1,a) and #h.on(b)==0 and h.toggle(1,b))
assert(h.clear(b) and open("habits","habits").on(a)[1]=="stretch" and h.on(b)[1]=="stretch")
local n=open("notes","notes")
assert(n.note()=="未归档笔记")
assert(n.write("第一\n<page>",1) and n.note()=="")
assert(n.write("page 2",-1) and n.note()=="第一\n<page>")
n=open("notes","notes")
assert(n.size()==2 and n.index()==1)
assert(n.write(n.note(),1) and n.note()=="page 2")
saved.notes={5,1,2,{}}
assert(not open("notes","notes").write("new",0) and saved.notes[1]==5)
saved.tasks={2,1,{{"malformed",{"20280230"}}},{}}
assert(not open("tasks","tasks").append("invalid"))
local first,second=open("test","habits"),open("test","habits")
assert(first.append("a") and not second.append("b"))
for day=0,6 do
    local grid=Journal.calendar("20280229",0,day)
    local offset=(2-day)%7
    assert(grid.days[1+offset]=="20280201" and grid.days[29+offset]==b and grid.days[30+offset]=="")
end
assert(Journal.calendar("20300131",1,0).selected=="20300228")
assert(Journal.calendar("20300131",-1,0).selected=="20291231")
assert(Journal.duration("23:59:59")==86399 and Journal.duration("1:03")==3780)
assert(Journal.duration("24:00")==86400 and not Journal.duration("24:01") and not Journal.duration("2:60"))
assert(Journal.time(3601.8)=="01:00:01")
local function restart() return Progress.open(store,"journal",{thresholds={1,250},after=3000}) end
local p=restart()
assert(p.revise(b,480.75,"diary 1"))
assert(restart().get("diary/"..b)=="diary 1")
p.tick(b,20)
assert(not p.revise(b,30,"wrong") and p.work(b)==500.75)
assert(p.revise(b,nil,"diary 2") and restart().work(b)==500.75)
assert(restart().get("diary/"..b)=="diary 2" and restart().points()==0)
writable=false
assert(not p.revise(a,nil,"retry") and not p.get("diary/"..a))

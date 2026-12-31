local fields,text,storage,clock,writable={},{},{},"20280229123000",true
self={}
function self:ui_set_value(key,v) fields[key]=v end
function self:ui_value(key) return fields[key] or "" end
function self:ui_text(key,v) text[key]=v end
function self:ui_class() end
function self:ui_visible() end
function self:read_save(key) return storage[key] end
function self:try_write_save(key,v) if writable then storage[key]=v end return writable end
function self:local_datetime() return clock end
local function open()
    datasets={canvas={journal={
        calendar="cal",week={"Su","Mo","Tu","We","Th","Fr","Sa"},
        tasks={slot="items",id="t",limit=6},habits={slot="daily",id="h",limit=6},
        notes={slot="memo",id="n",limit=25}},panels={messages={
            saved={en="saved"},invalid={en="invalid"},session={en="retry"},full={en="full"}}}}}
    dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
    dofile("assets_public/importers/unity/runtime/runtime_journal.lua")
    Account={profile=Progress.open(self,"work",{thresholds={1},after=30}),setting=function() return 1 end,
             text=function(v) return type(v)=="table" and v.en or v end}
    dofile("assets_public/importers/unity/runtime/unity_desk.lua")
    Desk.start()
end
local function act(id,op,n)
    local menu={id=id,panel={field=id.."-input"}}
    local item=op and {op=op,value=n}
    if id=="cal" then return Account.calendar(menu,item) end
    return Desk.panel(menu,item)
end
open()
act("n")
fields["n-input"]="memo 1"
act("n","note",1)
fields["n-input"]="memo 2"
assert(Desk.close())
act("t")
fields["t-input"]="water"
act("t","append")
act("t","mark",1)
act("t","clear")
act("h")
fields["h-input"]="run"
act("h","append")
act("h","mark",1)
act("cal")
assert(text["cal-weekday-0"]=="Mo" and text["cal-day-30"]=="29")
assert(text["cal-todo"]=="water" and text["cal-habits"]=="run")
fields["cal-diary"]="Leap day"
fields["cal-work"]="01:30"
act("cal","month",1)
assert(fields["cal-diary"]=="" and fields["cal-work"]=="00:00:00")
act("cal","month",0)
assert(fields["cal-work"]=="01:30:00" and fields["cal-diary"]=="Leap day")
fields["cal-work"]="26:99"
assert(not Desk.close() and text["cal-status"]=="invalid")
fields["cal-work"]="01:10:05"
writable=false
assert(not Desk.close() and text["cal-status"]=="retry")
writable=true
assert(Desk.close())
open()
act("n")
assert(fields["n-input"]=="memo 2")
act("n","note",-1)
assert(fields["n-input"]=="memo 1")
clock="20280301120000"
act("cal")
assert(text["cal-habits"]=="–")
act("cal","month",-1)
act("cal","date",30)
assert(text["cal-habits"]=="run" and text["cal-todo"]=="water")
assert(fields["cal-diary"]=="Leap day" and fields["cal-work"]=="01:10:05")
assert(Account.profile.points()==0 and Account.profile.total()==4205)

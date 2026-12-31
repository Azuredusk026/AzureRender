dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_episodes.lua")
local store,permit={},true
function store:read_save(id) return self[id] end
function store:try_write_save(id,changes) if not permit then return false end self[id]=changes return true end
local annual={key="anniversary",mode="tap",annual=true,exclude=4,after=0,index=7}
local visit={key="snow",mode="arrival",period={"20300301","20300302"},exclude=4,after=0,index=8}
local talk={key="concert",mode="tap",period={"20300315","20300317"},exclude=4,after=2,index=9}
local timer={arm="20321231235945",begin="20321231235955",["end"]="20330101000000",index=10}
local plan={ordered={annual,visit,talk},tutorial="open",countdown=timer,
            anniversary={reference="2004",leap="0229",fallback="0301"}}
local master={episodes={main={1,2,3,4,5},gate={episode=4},layout={choices={}},calendar=plan},
    chapters={},economy={thresholds={3},after=8}}
for i=1,10 do master.chapters[i]={id="story"..i} end
local user,s,time
local function begin(date,slot)
    time=date
    user=Progress.open(store,slot or "primary",master.economy)
    user.episodes=Episodes.open(master,user,function()return time end)
    s=assert(user.episodes.calendar)
end
begin("20300301000000")
assert(not s.active() and not user.episodes.allowed(master.chapters[8]))
assert(user.complete("open"))
begin("20300301000000")
assert(not s.active())
assert(user.saveStory({["login/stamp"]="20280605000000"}))
begin("20300301000000")
assert(s.active()==visit and not s.offer("tap") and s.offer("arrival")==master.chapters[8])
assert(not s.register(2,30) and not s.register(9,31) and not s.register(0,1))
permit=false
assert(not s.register(2,29) and not s.birthday())
permit=true
assert(s.register(2,29) and not s.register(4,7) and s.birthday()=="0229")
assert(s.active()==visit,"conditions are captured at setup")
begin("20300301000001")
assert(s.active()==annual and s.birthday()=="0229" and s.offer("tap")==master.chapters[7])
assert(not user.episodes.allowed(master.chapters[8]))
begin("20320228010000")
assert(not s.active())
begin("20320229010000")
assert(s.active()==annual)
begin("20320301000000")
assert(not s.active())
begin("20300315000000")
assert(not s.active() and not user.episodes.allowed(master.chapters[9]))
assert(user.complete("story1") and user.complete("story2"))
begin("20300315000000")
assert(s.active()==talk and s.offer("tap")==master.chapters[9])
assert(user.complete("story3"))
assert(not s.offer("tap"))
begin("20300316235959")
assert(not s.active())
assert(user.complete("story4"))
begin("20300316235959")
assert(s.active()==talk and user.episodes.allowed(master.chapters[9]))
assert(user.complete("story9") and not s.offer("tap"))
begin("20300317000000")
assert(not s.active() and user.episodes.allowed(master.chapters[9]))
assert(not user.episodes.allowed(master.chapters[7]))
time="20321231235944"
assert(not s.tick())
time="20321231235945"
assert(s.tick()=="arm" and not user.episodes.allowed(master.chapters[10]))
time="20321231235954"
assert(s.tick()=="wait")
time="20321231235955"
assert(s.tick()=="wait")
local op,book=s.tick(true)
assert(op=="play" and book==master.chapters[10] and user.episodes.allowed(book))
assert(not s.tick(true))
time="20330101000000"
assert(not user.episodes.allowed(book))
begin("20321231235957")
assert(s.tick()=="arm")
time="20330101000000"
assert(s.tick()=="cancel" and not user.episodes.allowed(master.chapters[10]))
assert(not s.tick())

datasets={canvas={account={slot="dates"},locale="en"},master=master}
master.text={caption={en="Please enter"},q={en="Register {1}/{0}?"},error={en="Invalid"},
             month={en="Month"},day={en="Day"},warning={en="One time only"}}
local text,values,visible={},{},{}
self=store
function self:ui_text(id,value)text[id]=value end
function self:ui_set_value(id,value)values[id]=value end
function self:ui_value(id)return values[id] end
function self:ui_visible(id,value)visible[id]=value end
local menu={id="birthday",messages={body="caption",question="q",error="error",month="month",day="day",warning="warning"}}
local function use(op)Account.birthday(menu,op and {op=op})end
local function open()
    begin("20340225114200","dates")
    dofile("assets_public/importers/unity/runtime/unity_account.lua")
    Account.profile=user
    use()
end
open()
assert(text["birthday-label1"]=="Day" and text["birthday-label2"]=="Month" and visible["birthday-fields"])
values["birthday-first"],values["birthday-second"]="31","4"
use("review")
assert(not s.birthday() and text["birthday-body"]:find("Invalid",1,true))
values["birthday-first"]="12"
use("review")
assert(not visible["birthday-fields"] and text["birthday-body"]=="Register 12/4?" and not s.birthday())
use("edit")
assert(visible["birthday-fields"] and values["birthday-first"]=="12")
use("save")
assert(not s.birthday())
use("review")
open()
assert(not s.birthday() and values["birthday-first"]=="")
values["birthday-first"],values["birthday-second"]="29","02"
use("review")
permit=false
use("save")
assert(not s.birthday() and visible["birthday-save"] and text["birthday-body"]:find("Invalid",1,true))
permit=true
use("save")
assert(s.birthday()=="0229" and not visible["birthday-save"] and not visible["birthday-fields"])
open()
assert(s.birthday()=="0229" and not visible["birthday-review"])
assert(text["birthday-body"]:find("29",1,true) and text["birthday-body"]:find("02",1,true))

-- Persist only committed numbers and authored slot identities across independent drivers.
local saved,writable,writes=nil,true,0
local function boot()
    local inputs,text,visible,hit={}, {},{},{}
    local settings={}
    for name,n in pairs({work=32,rest=7,loops=3}) do
        settings[name]={min=1,max=name=="loops" and 9 or 120,value=n,preset=n-1,up=name.."+",down=name.."-",
                        text=name,summary=name.."/label"}
    end
    local interval={start="run",pause="pause",reset="reset",run="active",idle="idle",summary="summary",
                    edit="edit",counter="cycle",phase="phase",time="time",base="base",rest="resting",shade="shade"}
    local elapsed={start="count",run="counting",pause="pause2",reset="reset2",phase="phase2",
                   time="duration",idle="wait",shade="shade2"}
    local store={prefix="timer/q/",mode=9,modes={interval=9,elapsed=14},slots={"aa","bb"},panel="o",
                 group="tools",lengths={name=5,work=3,rest=3,loops=1}}
    local form={id="o",trigger="edit",edit="idle",summary="summary",form="timerPresets",items={
        {id="apply",op="save",value=true},{id="first",op="start",value=1},{id="second",op="start",value=2}}}
    local labels={en="Timer"}
    local rate={minutes=1,award=10,hours=12}
    datasets={master={economy={thresholds={1,250},after=300,xp=rate,points=rate}},canvas={
        locale="en",account={level="level",slot="test"},labels={},menus={form},
        timers={settings=settings,storage=store,interval=interval,elapsed=elapsed,
                labels={elapsed=labels,work=labels,rest=labels,paused=labels}},
        switches={{trigger="down",show={"i","edit"},hide={"e"},timerMode=9},
                  {trigger="up",show={"e"},hide={"i","edit"},timerMode=14}}}}
    self={}
    function self:read_save(k) assert(k=="test") return saved end
    function self:try_write_save(k,v)
        assert(k=="test")
        if writable then saved=v writes=writes+1 end
        return writable
    end
    function self:pressed(k) return hit[k] end
    function self:ui_set_value(k,v) assert(type(v)=="string") inputs[k]=v end
    function self:ui_value(k) return assert(inputs[k],k) end
    function self:ui_text(k,v) text[k]=v end
    function self:ui_visible(k,v) visible[k]=v end
    function self:ui_image() end
    function self:ui_class() end
    function self:local_datetime() return "20261228093000" end
    for _,file in ipairs({"runtime_progress","unity_account","unity_timers","unity_controls"}) do
        dofile("assets_public/importers/unity/runtime/"..file..".lua")
    end
    local function fire(key,second)
        hit={}
        if key then hit[key=="close" and "ui.close" or "ui.click:"..key]=true end
        if second then hit["ui.click:"..second]=true end
        update(0)
    end
    fire()
    return fire,inputs,text,visible
end
local fire,inputs,text,v=boot()
assert(v.i and not v.e and text.work=="32" and writes==0)
fire("work+")
assert(text.work=="33" and text["work/label"]=="33" and writes==1)
writable=false
fire("work+")
fire("up")
assert(text.work=="33" and v.i and not v.e and writes==1)
writable=true
fire("up")
assert(v.e and not v.i and not v.edit)
shutdown()
fire,inputs,text,v=boot()
assert(v.e and not v.i and text.work=="33" and writes==2)
fire("run")
assert(timerInteraction()=="tap")
fire("count")
fire("down")
assert(timerInteraction()=="tapWork" and v.e and not v.tools)
fire("reset2")
fire("down")
assert(v.i and v.tools and v.edit)
fire("edit")
assert(v.o and not v["o-error"] and inputs["o-bb-work"]=="31" and inputs["o-aa-rest"]=="6")
local before=writes
inputs["o-aa-name"]="专注一"
fire("o-blur")
assert(v.o and writes==before+1)
fire("o-blur")
assert(writes==before+1)
inputs["o-bb-name"]="休み🎧"
inputs["o-bb-loops"]="9"
inputs["o-bb-work"]="120"
inputs["o-bb-rest"]="1"
for _,bad in ipairs({"121","0","-1","1.5","e2"," 7",""}) do
    inputs["o-aa-work"]=bad
    fire("first")
    assert(v.o and v["o-error"] and inputs["o-aa-work"]=="31" and timerInteraction()=="tap")
end
inputs["o-aa-name"]="123456"
fire("close")
assert(v.o and inputs["o-aa-name"]=="专注一")
writable=false
fire("second")
assert(v.o and v["o-error"] and inputs["o-bb-name"]=="休み🎧" and timerInteraction()=="tap")
assert(text.work=="33" and writes==before+1)
writable=true
fire("second","o-blur")
assert(not v.o and not v.tools and timerInteraction()=="tapWork" and text.work=="120" and writes==before+2)
fire()
assert(text.time=="02:00:00" and text.cycle=="1/9")
fire("up")
assert(v.i and timerInteraction()=="tapWork")
fire("reset")
fire("work+")
assert(writes==before+2 and v.tools and text.work=="120")
fire("edit")
inputs["o-aa-work"]="11"
fire("apply")
assert(not v.o and text.work=="120")
fire("edit")
inputs["o-aa-loops"]="1"
fire("close")
assert(not v.o and text.loops=="9")
fire("edit")
inputs["o-aa-name"]="2026"
fire()
self.ui_value=function()error("UI already detached") end
shutdown()
fire,inputs,text,v=boot()
assert(text.loops=="9" and text.work=="120" and text.rest=="1" and v.i)
fire("edit")
assert(inputs["o-aa-name"]=="2026" and inputs["o-aa-work"]=="11" and inputs["o-aa-loops"]=="1")
assert(inputs["o-bb-name"]=="休み🎧" and inputs["o-bb-work"]=="120")
fire("first")
assert(timerInteraction()=="tapWork" and text.work=="11" and text.loops=="1")
fire("reset")
assert(Account.profile.preferences({["timer/q/mode"]=99,["timer/q/work"]=0,["timer/q/bb/work"]="1.2"}))
shutdown()
fire,inputs,text,v=boot()
assert(v.i and text.work=="32")
fire("edit")
assert(inputs["o-bb-work"]=="31")

-- Exercise real Canvas dispatch, timing and transactions with independent driver instances.
local function rules()
    return {thresholds={1,250},after=300,xp={minutes=1,award=10,hours=12},points={minutes=1,award=10,hours=12}}
end
local saves, click, time = {}, nil, "20280229130405"
local writable = true
local function launch()
    local fields = {
        {id="Language",role="language",change="locale",page="basic",choices={"en","ko","ru"},initial="en",labels={"English","한국어","Русский"}},
        {id="Week",role="weekday",page="basic",choices={0,1,2},initial=0,labels={"0","1","2"}},
        {id="Clock",role="clock",change="clock",page="basic",choices={0,1},initial=0,labels={"24 h","12 h"}},
        {id="Rate",role="foreground",page="screen",target="window",field="rate",initial=60,lo=10,hi=250,step=5}
    }
    local menu={id="p",trigger="show",form="preferences",items={
        {id="next",op="adjust",value={"Language",1}},
        {id="time",op="adjust",value={"Clock",1}},
        {id="tab",op="tab",value="screen"},{id="rate",op="adjust",value={"Rate",1}}}}
    local timer={idle="idle",run="run",start="start",pause="pause",reset="reset",phase="phase",
                 time="digits",shade="shade",playIcon="play",pauseIcon="pause"}
    local labels={en="Work",ko="일",ru="Работа"}
    datasets={master={economy=rules(),text={}},canvas={
        locale="en",account={level="lv",slot="demo"},clock={date="date",time="time"},
        labels={head=labels},menus={menu},switches={},preferences={pages={"basic","screen"},fields=fields},
        timers={elapsed=timer, interval={start="interval"},settings={},labels={work=labels,rest=labels,paused=labels,elapsed=labels}}}}
    local state={text={},visible={},classes={}}
    self={}
    function self:read_save(k) return saves[k] end
    function self:try_write_save(k,v) if writable then saves[k]=v end return writable end
    function self:ui_class(k,c,v) state.classes[k..c]=v end
    function self:ui_visible(k,v) state.visible[k]=v end
    function self:ui_image() end
    function self:ui_text(k,v) assert(type(v)=="string") state.text[k]=v end
    function self:local_datetime() return time end
    function self:pressed(k) return k=="ui.click:"..(click or "") end
    function self:set(component,prop,value) state[component..prop]=value end
    for _, name in ipairs({"runtime_progress","runtime_preferences","unity_timers","unity_account","unity_controls"}) do
        dofile("assets_public/importers/unity/runtime/"..name..".lua")
    end
    function state.step(id,dt) click=id update(dt or 0.016) end
    state.step()
    return state
end

local a=launch()
assert(a.text.lv=="1" and a.text.time=="13:04" and a.windowrate==60)
a.step("show")
a.step("next")
assert(a.text.head=="일" and a.text["p-Language-value"]=="한국어")
a.step("time")
assert(a.text.time=="01:04 PM")
a.step("tab")
a.step("rate")
assert(a.windowrate==65 and a.visible["p-screen"])
writable=false
a.step("rate")
assert(a.windowrate==65)
writable=true
a.step("start")
a.step(nil,32)
a.step("pause")
a.step(nil,150)
a.step("pause")
a.step(nil,28)
a.step("reset")
assert(a.text.lv=="2" and saves.demo[3][3]==10 and saves.demo[3][4]==60)
a.step("start")
a.step(nil,6)
shutdown()
local b=launch()
assert(b.text.head=="일" and b.windowrate==65 and b.text.time=="01:04 PM")
assert(saves.demo[3][3]==11 and saves.demo[3][4]==66 and saves.demo[3][5]==0)
local c=launch()
assert(saves.demo[3][3]==11)
c.step("show")
c.step("next")
assert(c.text.head=="Работа")

dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
local stored,seen,sounds,moves={}, {}, {}, {}
local fail=false
local p={level=function()return 2 end,seen=function(k)return seen[k] end,
    story=function(k) return stored[k] end,permitted=function(kind,row) return row.key=="Snow" and seen.paid end}
function p.saveStory(fields)
    if fail then return false end
    for k,v in pairs(fields) do stored[k]=v end
    return true
end
function p.complete(key,fields)
    if not p.saveStory(fields) then return false end
    seen[key]=true
    return true
end
local host={date=function()return "20260214130500" end,
    command=function(row,recovering) moves[#moves+1]={row.op,recovering} end,
    line=function(row) sounds[#sounds+1]=row.text end}
local book={id="chapter",requires="lead",level=2,rows={
    {op="ChangeWindowView"},{op="Text",text="hello"},{op="WaitForSeconds",args={"1.5"}},
    {op="Selection",text="one",to=6},{op="Selection",text="two",to=8},
    {op="Text",text="path1"},{op="EndScenario"},
    {op="Text",text="path2"},{op="Jump",to=11},{op="Text",text="excluded"},
    {op="IfBetweenDateTime",args={"20260214000000~20260214235959"},to=12,otherwise=13},
    {op="VoiceText",text="date"},{op="EndScenario"}}}
assert(not Novel.allowed(book,p,{}))
seen.lead=true
assert(Novel.allowed(book,p,{}))
local function start(book,restart) return Novel.start(book,p,host,restart) end
local s=start(book)
assert(s.state.kind=="line" and sounds[1]=="hello" and moves[1][1]=="ChangeWindowView")
s.advance()
assert(s.state.kind=="wait")
s.tick(1.4)
assert(s.state.kind=="wait")
s.tick(.2)
assert(s.state.kind=="choice" and #s.state.choices==2)
assert(not s.choose(3) and s.state.kind=="choice")
assert(s.choose(2) and s.state.row.text=="path2")
assert(not seen.chapter)
s=start(book)
assert(s.state.row.text=="path2" and moves[#moves][2] and #sounds==3)
s.advance()
assert(s.state.row.text=="date")
fail=true
s.advance()
assert(s.state.kind=="error" and not seen.chapter)
fail=false
s.advance()
assert(s.state.kind=="done" and seen.chapter)
assert(p.story("pick/chapter/4")==2)
s=start(book)
s.advance()
s.advance()
assert(s.choose(1) and s.state.row.text=="path1")
s.advance()
assert(s.state.kind=="done" and p.story("pick/chapter/4")==1)

local intro={id="intro",rows={{op="StartSelectOnce"},
    {op="TutorialSelection",text="focus",to=4,args={"A","1"}},
    {op="TutorialSelection",text="done",to=6,args={"B","5"}},
    {op="Text",text="focus"},{op="Jump",to=2},{op="Text",text="go"}}}
s=start(intro)
assert(s.choose(1))
s.advance()
assert(s.state.choices[1].used and not s.choose(1))
s=start(intro)
assert(s.state.choices[1].used and s.choose(2))
s.advance()
assert(seen.intro and s.state.kind=="done")
local extra={id="night",args={"Snow"},content="PurchaseEnvironment",rows={{op="Text",text="hello"}}}
local context={environments={Snow={key="Snow"}}}
assert(not Novel.allowed(extra,p,context))
seen.paid=true
assert(Novel.allowed(extra,p,context))
local loop={id="loop",rows={{op="Jump",to=1}}}
assert(start(loop).state.kind=="error" and not seen.loop)
local bad={id="gap",rows={{op="VoiceText"}}}
assert(not Novel.allowed(bad,p,context))
local choices={id="repeat",rows={{op="AddTextLoop",text="a"},{op="AddTextLoop",text="b"},
 {op="StartTextLoop",to=4,args={"1","1","ref",".25"}},{op="Selection",to=5,text="exit"},{op="Text",text="ok"}}}
local function cycle()
    host.random=function()return 0 end
    return start(choices)
end
stored["route/repeat"]="1,2"
s=cycle()
assert(stored["route/repeat"]=="1,2,3,4")
local length=#sounds
assert(s.state.kind=="choice" and s.state.loop and not s.state.ready and not s.choose(1))
s.tick(.9,false)
assert(#sounds==length)
s.tick(.11,false)
assert(s.state.row.text=="a" and sounds[#sounds]=="a")
s.tick(3,true)
assert(not s.state.ready)
s.tick(.26,false)
assert(s.state.ready and #sounds==length+1)
s.tick(.8,false)
s.tick(1,false)
assert(s.state.ready and sounds[#sounds]=="b" and #sounds==length+2)
assert(stored["route/repeat"]=="1,2,3,4")
s=cycle()
assert(not s.choose(1))
s.tick(1,false)
s.tick(.3,false)
assert(s.choose(1) and s.state.row.text=="ok")
length=#sounds
s.tick(15,false)
assert(#sounds==length)
s.advance()
assert(seen["repeat"] and stored["pick/repeat/4"]==1)
assert(start({id="empty-loop",rows={{op="StartTextLoop",to=2,args={"1","2","ref","0"}},
        {op="Selection",to=3,text="exit"},{op="EndScenario"}}}).state.kind=="error")

-- A damaged route must fall back to the first line without applying an unrelated row.
for _,route in ipairs({"10","1,2,6","1,2,3,4,8","1,2,3,5,8,9,10","1,2,3,5,8,9,11,12,13,12",
                      "1,2,3,5","1,2,3,4,6,7,10","1,,2","1.0,2"}) do
    stored["route/chapter"]=route
    s=start(book)
    assert(s.state.row and s.state.row.text=="hello" and stored["route/chapter"]=="1,2",route)
end
local pose
local director=Novel.perform({actor={pose=function(...) pose={...} end},audio={say=function()return false end}})
director.command({op="ChangeMotion",body=19,face=3,scale=0.2},true)
director.continue({op="Text",body=-1,face=13,scale=.5})
director.line({op="Text",body=-1,face=-1,scale=.3})
assert(pose[1]==19 and pose[2]==13 and pose[3]==.3 and pose[4]==false)

local example={id="read",timing="Break",rows={{op="Text",text="a"}}}
local played={seen=function() return true end}
assert(Novel.allowed(example,played,{}))
assert(not Novel.allowed(example,played,{timing="GameStart"}))
example.timing="GameStartAndBreak"
example.content="Hat"
assert(not Novel.allowed(example,played,{timing="Break",condition=function() return false end}))
assert(Novel.allowed(example,played,{timing="Break",condition=function() return true end}))

-- Delayed motion must not be replaced by the next line until the trailing wait elapses.
local commands={
    {op="ChangeMotion",body=15,face=2,args={"0.5","2"},ease=2},
    {op="Text",text="second",body=-1,face=-1},
    {op="ChangeMotion",body=16,face=3,args={"1","0"}},
    {op="Text",text="last",body=-1,face=-1}}
local stages={}
local function queued(reset)
    local voice={say=function()return false end}
    local host=Novel.perform({actor={pose=function(...)stages[#stages+1]={...}end},audio=voice})
    return Novel.start({id="timed",rows=commands},p,host,reset)
end
local timed=queued(true)
assert(timed.state.motion and timed.state.remaining==2.5 and #stages==0)
timed.tick(.25)
assert(#stages==0)
timed.tick(.25)
assert(#stages==1 and stages[1][1]==15 and stages[1][6]==2)
timed.tick(1.75)
assert(#stages==1)
timed.tick(.25)
assert(#stages==2 and timed.state.kind=="line")
timed=queued(false)
assert(timed.state.kind=="line" and #stages==3 and stages[3][1]==15)
timed.advance()
assert(timed.state.motion and timed.state.remaining==1)
timed.advance()
assert(#stages==5 and stages[4][1]==16 and timed.state.row.text=="last")
timed=queued(true)
timed.tick(3)
assert(timed.state.kind=="line" and #stages==7)

local instant=Novel.perform({actor={pose=function()end,motionSeconds=function(id)assert(id==19) return 2.4 end},
    audio={}})
local held=instant.command({op="ChangeMotion",body=19,args={"0","-1"}})
assert(held.motion and held.remaining==2.4)
assert(instant.command({op="ChangeMotion",args={"0","-3"}}).reason=="duration")

-- Restoring a choice before another line must reinstate the preceding pose without replaying speech.
do
    local held={}
    local stage=Novel.perform({audio={say=function()error("replayed previous voice") end},
        actor={pose=function(...) held[#held+1]=table.pack(...) end},gear={}})
    local choice={id="held",rows={
        {op="Text",body=23,face=5,scale=1,text="old"},
        {op="ChangeMotion",body=41,face=-1,scale=.2,speed=.1},
        {op="Selection",text="next",to=4},
        {op="EndScenario"}}}
    stored["route/held"]="1,2,3"
    assert(Novel.start(choice,p,stage,false).state.kind=="choice")
    assert(#held==1 and held[1][1]==41 and held[1][2]==5 and held[1][3]==.2 and held[1][4]==false)
end

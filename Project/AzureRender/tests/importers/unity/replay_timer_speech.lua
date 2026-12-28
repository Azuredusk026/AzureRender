-- Resolve every compiled selector against actual chapter indexes and exercise both mounted clocks.
local master,view=datasets.master,datasets.canvas
local plan,books=master.timerSpeech,master.chapters
local groups,used,assets,entries=0,{},{},0
local function exercise(phase,mode,rule)
    local pool=rule[mode]
    if not pool then return end
    groups=groups+1
    local remaining={}
    for _,id in ipairs(pool) do remaining[id]=true end
    local v={planned=0,span=0,total=0,cycle=1}
    if rule.when=="plannedMin" then v.planned=rule.seconds
    elseif rule.when=="gapMax" then v.gap=rule.seconds
    elseif rule.when=="spanMin" or rule.when=="spanMax" then v.span=rule.seconds
    elseif rule.when=="totalMin" or rule.when=="totalMax" then v.total=rule.seconds
    elseif rule.when=="midway" then
        v.midway=true
        for _,earlier in ipairs(plan[phase]) do
            if earlier.when=="totalMax" then v.total=earlier.seconds+1 end
        end
    else assert(rule.when==nil) end
    local choose=Conversation.timer(plan,books,function()return rule.when and 0 or .999999 end)
    for i=1,#pool do
        local id=assert(choose(phase,mode,v))
        assert(remaining[id] and not used[id],phase.." "..mode.." "..(rule.when or "ordinary"))
        used[id],remaining[id]=true,nil
        local book=books[id]
        assert(#book.rows==1 and book.rows[1].op==view.actor.voiceTiming.command)
        local asset=assert(master.voices[book.rows[1].text])
        assert(clips[asset] and clips[asset]>0)
        assets[asset]=true
        entries=entries+1
    end
    assert(not next(remaining))
end
for _,phase in ipairs({"begin","rest","finish"}) do
    for _,rule in ipairs(plan[phase]) do
        exercise(phase,"interval",rule)
        exercise(phase,"elapsed",rule)
    end
end
local count=0
for _ in pairs(assets) do count=count+1 end
local timer=view.timers
local interval,elapsed=timer.interval,timer.elapsed
datasets.flow=nil
update(.01)
local signal=Dialogue.signal
local keys={}
function Dialogue.signal(name,id)
    assert(used[id] and signal(name,id),name)
    keys[#keys+1]=name
    return true
end
local function frame(dt,button)
    timerStep(dt,function(id)return button and button==id end,function()end)
end
timerPreset({work=1,rest=1,loops=2})
frame(0,interval.start)
frame(12)
frame(0,interval.pause)
frame(1,interval.pause)
assert(#keys==1)
frame(48)
frame(60)
frame(60)
assert(timerInteraction()=="tap")
if timer.storage then
    for _,switch in ipairs(view.switches) do
        if switch.timerMode==timer.storage.modes.elapsed then timerSwitch(switch) end
    end
end
frame(1,elapsed.start)
frame(10)
frame(0,elapsed.pause)
frame(1,elapsed.pause)
frame(15)
frame(0,elapsed.reset)
assert(timerInteraction()=="tap")
assert(table.concat(keys,",")=="begin,rest,begin,finish,countBegin,countRest,countBegin,countFinish")
return string.format('{"groups":%d,"instructions":%d,"assets":%d,"transitions":%d}',groups,entries,count,#keys)

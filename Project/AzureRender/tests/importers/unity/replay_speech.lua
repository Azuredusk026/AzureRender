-- Exercise the mounted services through the event row format of AnimationStateMachine.
local view,master=datasets.canvas,datasets.master
local node=view.actor.node
local voice=view.mixer.channels.voice
local events,patch={},{}
function Node:take_animation_events()
    if self.id~=node then return {} end
    local rows=events
    events={}
    return rows
end
function Node:set_animation_parameters(fields)
    if self.id==node then for _,pair in ipairs(fields) do patch[pair[1]]=pair[2] end end
end
data[node]["azure.animator"].state=view.actor.phases.rest.state
datasets.flow=nil
update(.01)
local plays,suppressed,hidden=0,0,0
local function emit(sample)
    events={sample}
    Account.actor.step(.001,"rest",false)
    assert(#events==0)
end
local backup=math.random
local setting=Account.setting
function Account.setting(k,default)
    if k=="selfTalk" then return true end
    return setting(k,default)
end
for _,sample in ipairs(samples) do
    local rule=view.actor.events[sample[1]].voice
    for k,id in ipairs(rule.choices) do
        local row=master.chapters[id].rows[1]
        local grant=rule.chance~=nil
        math.random=function()
            if grant then grant=false return 0 end
            return (k-.5)/#rule.choices
        end
        Account.audio.advance(100)
        assert(not sources[voice])
        emit(sample)
        local playing=assert(sources[voice],sample[1])
        assert(playing.asset==master.voices[row.text],row.text)
        assert(patch[view.actor.talk]==Novel.mouth(row))
        local show=Account.text(row.text):find("%S")~=nil
        assert(visible["unity-voice-line"]==show and text["unity-voice-line"]==Account.text(row.text))
        if not show then hidden=hidden+1 end
        plays=plays+1
        emit(sample)
        assert(sources[voice]==playing)
        suppressed=suppressed+1
        time=time+playing.duration+2
        Dialogue.step(playing.duration+2,function()return false end,false,false)
        assert(not sources[voice] and not visible["unity-voice-line"] and not patch[view.actor.talk])
    end
end
math.random=backup
Account.setting=setting
return string.format('{"plays":%d,"suppressed":%d,"hidden":%d,"samples":%d}',plays,suppressed,hidden,#samples)

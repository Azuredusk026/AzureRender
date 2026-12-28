-- Only the base animator runs natively. Input, media position and storage belong
-- to the isolated replay host. No injection of voice markers or playback states.
local view,master=datasets.canvas,datasets.master
local actor=view.actor
local node=actor.node
local body=data[node]["azure.animator"]
local plan=actor.voiceTiming
local voice=view.mixer.channels.voice
local current,heard,triggered
local states,marks,spoken=0,0,0
local frames,observations=0,{}
local dt=1/30
function Node:set_animation_parameters(pairs)
    if self.id~=node then return end
    machine.patch(pairs)
    if current then
        for _,p in ipairs(pairs) do
            if p[1]==actor.input and p[2]==current.body then triggered=true end
        end
    end
end
function Node:set_animation_parameter(name,kind,value)
    if self.id==node then machine.patch({{name,value}}) end
end
function Node:take_animation_events()
    if self.id~=node then return {} end
    local events=machine.events()
    for _,e in ipairs(events) do
        if current and e[1]==plan.event and e[5]==tonumber(current.args[1]) then
            local track=plan.tracks[tostring(current.body)]
            local marker=track and track.markers[tostring(e[5])]
            if marker and e[11]==marker.state and e[14]==marker.clip and e[3]==marker.ordinal then
                heard=heard or frames
            end
        end
    end
    return events
end
local play=Node.try_audio_play
function Node:try_audio_play()
    if self.id==voice then
        assert(current and data[voice]["azure.audio-source"].asset==master.voices[current.text],"wrong asset")
        if current.body~=plan.skip and tonumber(current.args[2])~=plan.after then
            assert(heard==frames,"unsynchronized "..current.id)
            marks=marks+1
        else
            assert(not triggered,"unexpected early motion "..current.id)
        end
        spoken=spoken+1
    end
    return play(self)
end
local function find(id)return self:find(id)end
local function tick()
    time=time+dt
    frames=frames+1
    body.state=machine.advance(dt)
    Account.audio.advance(dt)
    Dialogue.step(dt,function()return false end,false,false)
    Account.actor.step(dt,"rest",false)
end
datasets.flow=nil
math.randomseed(17)
update(dt)
for _,case in ipairs(cases) do
    machine.reset()
    body.state=actor.phases.rest.state
    Account.actor=Actor.open(actor,find,Account.gear,Account.audio)
    Dialogue.init(function()return true end)
    local book=master.chapters[case.index]
    current,heard,triggered=book.rows[case.position],nil,false
    local track=plan.tracks[tostring(current.body)]
    local initial,started=spoken,frames
    if case.greeting then Account.actor.greet() end
    assert(Dialogue.signal("timed",case.index),current.id)
    local entered,completed=false,false
    for _=1,math.ceil(2*plan.timeout/dt) do
        tick()
        if track and body.state==track.state then entered=true end
        if sources[voice] then
            local line=Account.text(current.text)
            assert(visible["unity-voice-line"]==(line:find("%S")~=nil))
            assert(text["unity-voice-line"]==line)
        end
        if spoken>initial and not sources[voice] and not Account.actor.timing.active() then
            completed=true
            break
        end
    end
    if not completed or spoken~=initial+1 or track and not (triggered and entered) then
        error(string.format("%s state=%s starts=%d trigger=%s marker=%s elapsed=%.2f",
            current.id,body.state,spoken-initial,tostring(triggered),tostring(heard),(frames-started)*dt))
    end
    if entered then states=states+1 end
    observations[#observations+1]=string.format("[%d,%d,%d]",current.line,frames-started,heard and heard-started or -1)
end
return string.format('{"spoken":%d,"entered":%d,"synced":%d,"frames":%d,"traces":[%s]}',
                     spoken,states,marks,frames,table.concat(observations,","))

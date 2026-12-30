-- Continuous automatic story playback on the production base Animator, with isolated media and saves.
local view,master=datasets.canvas,datasets.master
local spec=view.actor
local body=data[spec.node]["azure.animator"]
local dt=1/30
local frames,lines,played,offers,moves,hits,shown,beats=0,0,0,0,0,0,0,0
local errors,program={},{}
local controls,pending,swaps={},nil,0
for role,prop in pairs(view.equipment.props) do
    if prop.count then
        for _,layer in ipairs(view.equipment.layers) do
            if #layer.axes==1 and layer.axes[1]==prop.slot then controls[role]=layer.parameter end
        end
    end
end
local focus,goal,entered,first,requested,observed
local cycle,restoring,restored,lastRest
local exits={}
if spec.cycle then
    local open=Activities.open
    function Activities.open(...)
        cycle=open(...)
        local enter=cycle.enter
        function cycle.enter(phase)
            enter(phase)
            if phase=="rest" then lastRest=assert(cycle.current(phase)).base end
        end
        return cycle
    end
end
local function current()
    if not cycle then return spec.phases.rest end
    local active=cycle.current("rest")
    if active then return active.base end
    -- A pending chapter temporarily hides the active rest choice.
    assert(Account.actor.phase()=="invite" and lastRest,"Missing rest activity before invitation")
    return lastRest
end
local function stateLabel(value)
    assert(not value:find('[%c\\"]'))
    return '"'..value..'"'
end

local function sample()
    if goal and not entered then
        if body.state==goal then hits=hits+1 entered=true
        elseif observed[#observed]~=stateLabel(body.state) then observed[#observed+1]=stateLabel(body.state) end
    end
end
local function settle()
    if goal and not entered then
        local _,_,age=machine.sample()
        errors[#errors+1]=string.format('[%s,%d,%s,%s,%d,%d,[%s],%.7f]',
            stateLabel(focus.id),first,stateLabel(goal),stateLabel(body.state),frames-first,requested,
            table.concat(observed,","),age)
    end
    goal=nil
end
local function detect(fields)
    if not focus then return end
    for _,pair in ipairs(fields) do
        if pair[1]==spec.input then
            settle()
            moves=moves+1
            first,requested=frames,pair[2]
            observed={stateLabel(body.state)}
            goal=assert(spec.objects.entryStates[tostring(pair[2])])
            entered=false
        end
    end
end
function Node:set_animation_parameters(fields)
    if self.id~=spec.node then return end
    detect(fields)
    machine.patch(fields)
end
function Node:set_animation_parameter(key,kind,value)
    if self.id==spec.node then machine.patch({{key,value}}) end
end
function Node:play_animation_state(state,fields)
    if self.id~=spec.node then self:set("azure.animator","state",state) return end
    detect(fields)
    if restoring then
        for _,pair in ipairs(fields) do if pair[1]==spec.input then restored=pair[2] end end
    end
    body.state=machine.play(fields,state)
    sample()
end
function Node:take_animation_events()
    if self.id~=spec.node then return {} end
    local batch=machine.events()
    for _,event in ipairs(batch) do
        local action=spec.events[event[1]]
        if action and action.parts and action.parts[event[11]] then
            local pose=assert(spec.objectPoses[event[11]])
            assert(not pending)
            pending={key=assert(controls[pose.role]),index=action.parts[event[11]]}
        end
        if action and action.animator and action.animator.payload then
            program[#program+1]={name=event[1],state=event[7],frame=frames}
        end
        beats=beats+1
    end
    return batch
end
local play=Node.try_audio_play
function Node:try_audio_play()
    if self.id==view.mixer.channels.voice then played=played+1 end
    return play(self)
end
datasets.flow=nil
math.randomseed(42)
update(dt)
local choiceIds={}
for _,item in ipairs(view.novel.stage.items) do
    if item.op=="choice" then choiceIds[item.value]=item.id end
end
local start,session=Novel.start
local silent,utterances=0,0
function Novel.start(book,user,host,...)
    focus=book
    local line=host.line
    function host.line(row,...)
        local previous=played
        line(row,...)
        utterances=utterances+1
        local asset=master.voices[row.text]
        if asset then
            assert(played==previous+1 and sources[view.mixer.channels.voice].asset==asset,row.text)
        else
            assert(played==previous)
            silent=silent+1
        end
    end
    session=start(book,user,host,...)
    return session
end
local release=Account.actor.release
function Account.actor.release()
    settle()
    focus=nil
    restoring,restored=true,nil
    release()
    restoring=false
    assert(restored and restored==current().value and body.state==current().state,"Invalid immediate restoration")
end
local records={}
local function run(item)
    machine.reset()
    body.state=machine.sample()
    local book=master.chapters[item.index]
    -- Archive eligibility uses an isolated, previously completed profile. Keep the real menu,
    -- auto-advance, choices, end-of-chapter saving and room restoration on the production path.
    function Node:local_datetime() return item.stamp end
    assert(Account.profile.complete(book.id))
    local before,trace,previous=frames,1,nil
    local start=current().value
    restored=nil
    assert(Dialogue.play(book,nil,true,true),book.id)
    local prefix=view.novel.stage.id.."-"
    for i=1,54000 do
        local s=session.state
        if s.kind=="done" then
            assert(trace==#item.trace+1 and not focus and not Dialogue.active() and not pending)
            assert(not visible[view.novel.stage.id] and not Account.profile.story("route/"..book.id))
            for _,id in ipairs(spec.hidden or {}) do assert(not data[id]["azure.renderable"].visible) end
            assert(restored,book.id.." missing restore input")
            exits[#exits+1]=string.format("[%d,%d,%s]",start,restored,stateLabel(body.state))
            records[#records+1]=string.format('[%s,%d,%d,%d]',stateLabel(book.id),before,frames,trace-1)
            return
        end
        assert(visible[view.novel.stage.id] and s.kind~="error",book.id.." "..tostring(s.reason))
        if s.kind=="line" and s~=previous then
            local label=Account.text(s.row.text)
            assert(label=="" or text[prefix.."text"]==label,s.row.text)
            lines=lines+1
        elseif s.kind=="choice" and s.ready then
            local index=assert(item.trace[trace])
            local target=assert(choiceIds[index])
            assert(visible[prefix.."replies"] and visible[target] and not s.choices[index].used)
            pressed="ui.click:"..target
            trace=trace+1
            offers=offers+1
        elseif s.kind=="cue" then
            pressed="ui.click:"..spec.trigger
        end
        previous=s
        time=time+dt
        frames=frames+1
        local cursor=#program
        body.state=machine.advance(dt)
        if pending then
            assert(machine.surfaces(pending.key)==pending.index,book.id)
            pending=nil
            swaps=swaps+1
        end
        sample()
        update(dt)
        pressed=false
        for n=cursor+1,#program do
            local row=program[n]
            for _,node in ipairs(spec.events[row.name].animator.nodes) do
                assert(data[node]["azure.renderable"].visible and data[node]["azure.animator"].state==row.state)
            end
            shown=shown+1
        end
    end
    error("Continuous replay did not terminate "..book.id.." "..session.state.kind)
end
for _,item in ipairs(scenarios) do run(item) end
local changes={}
for _,row in ipairs(program) do
    changes[#changes+1]=string.format('["%s",%d]',row.state,row.frame)
end
assert(utterances==played+silent)
return string.format('{"paths":%d,"frames":%d,"lines":%d,"voices":%d,"choices":%d,"moves":%d,'
    ..'"matched":%d,"events":%d,"shown":%d,"silent":%d,"swaps":%d,"missed":[%s],"payloads":[%s],'
    ..'"records":[%s],"exits":[%s]}',
    #scenarios,frames,lines,played,offers,moves,hits,beats,shown,silent,swaps,table.concat(errors,","),
    table.concat(changes,","),table.concat(records,","),table.concat(exits,","))

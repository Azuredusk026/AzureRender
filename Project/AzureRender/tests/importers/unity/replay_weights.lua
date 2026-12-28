-- Drive each authored probability interval, including the lowest probability one.
-- The animator host advances along the compiled paths without rendering a frame.
local count,loops,pulses=0,0,0
local function replay(phase,plan,choice,roll)
    local base=actor.phases[phase]
    local body={state=base.state,params={}}
    function body:get(_,name)assert(name=="state")return self.state end
    function body:set_animation_parameters(fields)
        for _,v in ipairs(fields)do self.params[v[1]]=v[2] end
    end
    function body:take_animation_events()return {} end
    local function rate()return roll end
    local a=Actor.open(actor,function()return body end, {},{},rate)
    if a.phase()~=phase then
        a.step(.1,phase)
        local move=actor.moves[phase]
        if move then
            body.state=move.state
            a.step(move.duration+.01,phase)
            body.state=base.state
        end
    end
    assert(a.phase()==phase)
    local minimum=math.max(base.duration,plan.interval[2])+.001
    a.step(minimum,phase)
    assert(not a.busy() and (not body.params[actor.input] or body.params[actor.input]==base.value))
    a.step(minimum,phase)
    assert(a.busy() and body.params[actor.input]==choice.value,"missed motion "..choice.value)
    if choice.trigger then
        assert(body.params[choice.trigger])
        pulses=pulses+1
    else
        assert(choice.state and choice.duration>0)
        loops=loops+1
    end
    roll=0
    for _,state in ipairs(choice.path) do
        body.state=state
        a.step(.02,phase)
        assert(a.busy())
    end
    if choice.trigger then
        body.state=base.state
        a.step(.1,phase)
    else
        a.step(math.max(choice.duration,(choice.delay or plan.interval)[2])+.01,phase)
    end
    assert(not a.busy() and body.params[actor.input]==base.value)
    count=count+1
end
for phase,plan in pairs(actor.weights) do
    local boundary=1
    for _,choice in ipairs(plan.choices) do boundary=boundary-choice.add end
    for _,choice in ipairs(plan.choices) do
        if choice.add>0 then replay(phase,plan,choice,boundary+choice.add*.5) end
        boundary=boundary+choice.add
    end
    assert(math.abs(boundary-1)<.00001)
end
assert(count>0 and count==loops+pulses)
return string.format('{"actions":%d,"loops":%d,"triggers":%d}',count,loops,pulses)

-- Drive each authored probability interval, including the lowest probability one.
-- The animator host advances along the compiled paths without rendering a frame.
local count,loops,pulses,finite=0,0,0,0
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
    local function tick(dt)
        a.step(dt,phase=="invite" and "rest" or phase,false,phase=="invite")
    end
    if a.phase()~=phase then
        tick(.1)
        local move=actor.moves[phase]
        if move then
            body.state=move.state
            tick(move.duration+.01)
            body.state=base.state
        end
    end
    assert(a.phase()==phase)
    local minimum=math.max(base.duration,plan.interval[2])+.001
    if not plan.persistent then tick(minimum) end
    assert(not a.busy() and (not body.params[actor.input] or body.params[actor.input]==base.value))
    tick(minimum)
    if plan.looks then assert(body.params[actor.look]==plan.looks[tostring(base.value)][1]) end
    assert(a.busy() and body.params[actor.input]==choice.value,"missed motion "..choice.value)
    if choice.trigger then
        assert(body.params[choice.trigger])
        pulses=pulses+1
    else
        assert(choice.state and choice.duration>0)
        if choice.finite then finite=finite+1 else loops=loops+1 end
    end
    roll=0
    for _,state in ipairs(choice.path) do
        body.state=state
        tick(.02)
        assert(a.busy())
    end
    if choice.trigger then
        body.state=base.state
        tick(.1)
    else
        tick(math.max(choice.duration,(choice.delay or plan.interval)[2])+.01)
        if plan.looks then assert(body.params[actor.look]==plan.looks[tostring(choice.value)][1]) end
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
assert(count>0 and count==loops+pulses+finite)
return string.format('{"actions":%d,"loops":%d,"triggers":%d,"finite":%d}',count,loops,pulses,finite)

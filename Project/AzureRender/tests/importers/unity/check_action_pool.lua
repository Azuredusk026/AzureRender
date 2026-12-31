dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
local body={state="Desk"}
function body:get()return self.state end
function body:take_animation_events()return {} end
function body:set_animation_parameters(rows)
    for _,v in ipairs(rows) do self[v[1]]=v[2] end
end
local motion={value=33,state="Lean",duration=.6,add=.6,take=1,cooldown={4,4},delay={6,6}}
local plan={initial=12,interval={2,2},persistent=true,choices={motion},
            looks={["30"]={1,1},["33"]={0,.5},exit={0,1}}}
local spec={node="hero",events={},input="motion",gestures={},moves={},weights={invite=plan},
    phases={rest={state="Desk",value=9,duration=1},work={state="Work",value=22,duration=1},
            invite={state="Ask",value=30,duration=.4}},
    stage={state="Scene",value=1},look="look",face="face",talk="talk",defaultEase=5}
local actor=Actor.open(spec,function()return body end,{}, {},function()return .9 end)
local function step(dt,want,layout)actor.step(dt,layout or "rest",false,want)end
step(.1,true)
assert(actor.phase()=="invite" and body.motion==30 and not actor.inviting())
body.state="Ask"
step(.5,true)
assert(actor.inviting() and body.look==.25)
step(.5,true)
assert(body.look==1 and body.motion==30)
step(1.1,true)
assert(body.motion==33 and actor.busy())
body.state="Lean"
step(.5,true)
assert(body.look==0 and actor.inviting())
step(5,true)
assert(body.motion==33)
step(.55,true)
assert(body.motion==30)
body.state="Ask"
step(1,true)
assert(body.look==1)
-- A timer cuts the invitation short. Accumulated weights survive this exit.
step(.1,false,"work")
assert(not actor.inviting() and body.motion==22 and actor.phase()=="work")
body.state="Work"
step(1,false,"work")
assert(body.look==0)
step(.1,false)
body.state="Desk"
step(.1,true)
assert(body.motion==33)
body.state="Lean"
step(.2,true)
actor.enter()
assert(not actor.inviting() and body.motion==1)
actor.pose(11,2,.3,true)
step(1,true)
assert(body.motion==11 and body.look==.3)
actor.release()
assert(body.motion==9 and actor.phase()=="rest")
step(.1)
assert(not actor.inviting())

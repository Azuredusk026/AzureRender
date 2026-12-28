-- Verify route recovery without touching user files. The simulated hosts record
-- the requested effects. Native playback is validated as a separate observation.
local storage={}
function storage:read_save(k) return self[k] end
function storage:try_write_save(k,v) self[k]=v return true end
local function load() return Progress.open(storage,"test",rules) end
local user=load()
local metrics={routes=0,books=0,restored=0,choices=0,leads=0,clicks=0,focused=0,voices=0,
    silent=0,music=0,ambient=0,tones=0,looks=0,motions=0,windows=0,credits=0,creditPages=0}
for i=1,12 do assert(user.tick(string.format("202612%02d",i),43200) and user.settle()) end
local context={environments=data.environments}
local guide=cfg.directions
local function runCase(book,path)
  local id=book.id
  local saved="route/"..id
  local item,window,actor
  local state,layer={}, {}
  local current,talker
  local player={}
  function player:ui_visible(key,on)
     state[key]=on
     if on and key:sub(1,#guide.credits.id+1)==guide.credits.id.."-" then
        metrics.creditPages=metrics.creditPages+1
     end
  end
  function player:ui_class(key,k,on) layer[key.."/"..k]=on end
  local audio={}
  function audio.say(key)
     talker=key
     if not data.voices[key] then metrics.silent=metrics.silent+1 return false end
     metrics.voices=metrics.voices+1 return true
  end
  function audio.score(name)
     assert(data.music[name],name)
     metrics.music=metrics.music+1
  end
  function audio.scene(name) assert(data.loops[name] or data.events[name],name) metrics.ambient=metrics.ambient+1 end
  function audio.sound(name)assert(data.sounds[name]) metrics.tones=metrics.tones+1 end
  function audio.scoreVolume(v) assert(tonumber(v)) end
  function audio.stop(name)if name=="voice"then talker=nil end end
  local group={actor={pose=function(b,f,l,v,duration)
      if l then metrics.looks=metrics.looks+1 end
      if b and b>=0 then metrics.motions=metrics.motions+1 end
      actor=b or actor
     end, release=function()actor=nil end},
     gear={preview=function(k) if not data.skins[k]then return false end item=k return true end,
      restore=function() item=nil end},
     scenery={preview=function(k,on)assert(data.environments[k],k) window=k metrics.windows=metrics.windows+1 end,
      restore=function() window=nil end},audio=audio,
     archive=true,date=function()return path.stamp end}
  local function start(reset)
     group.direction=Direction.open(player,cfg,"actor")
     current=Novel.perform(group)
     return Novel.start(book,user,current,reset)
  end
  local function clear()
     current.stop()
     assert(not item and not window and not actor and not state[guide.prompt] and not state[guide.fade])
     for _,info in pairs(guide.focus) do assert(not state[info.id])end
     for n=1,guide.credits.pages do assert(not state[guide.credits.id.."-"..n])end
  end
  local trace=1
  local s=start(true)
  for k=1,512 do
     local step=s.state
     local kind=step.kind
     group.direction.paint(step)
     if kind=='done'then
        clear()
        assert(user.seen(id) and (user.story(saved)or "")=="" and trace==#path.trace+1,id)
        user=load()
        assert(not user.blocked and user.seen(id))
        metrics.routes=metrics.routes+1
        return
     end
     local row=book.rows[step.index]
     if kind=='lead' then
        metrics.leads=metrics.leads+1
        local wait=step.remaining
        s.tick(wait/2)
        assert(s.state==step)
        s.tick(wait/2)
     elseif kind=='line' or kind=='choice'then
        local before=user.story(saved)
        local n,keys=step.index,{}
        for x,choice in ipairs(step.choices or {})do keys[x]=choice.used end
        clear()
        user=load()
        assert(not user.blocked)
        s=start(false)
        if s.state.kind=='lead'then s.tick(601)end
        assert(s.state.index==n and s.state.kind==kind and user.story(saved)==before,id.." #"..n)
        metrics.restored=metrics.restored+1
        if kind=="line" then
          assert(s.state.row.text==talker,id)
          current.quiet()
          s.advance()
        else
          for x,choice in ipairs(s.state.choices)do assert(keys[x]==choice.used)end
          if s.state.loop then
             for _=1,220 do s.tick(.1,false) end
             assert(s.state.ready and user.story(saved)==before)
          end
          local which=path.trace[trace]
          current.quiet()
          assert(which and s.choose(which),id.." choice "..trace)
          trace=trace+1
          metrics.choices=metrics.choices+1
        end
     elseif kind=='cue' then
        assert(step.index and state.actor and state[guide.prompt])
        s.tick(600)
        assert(s.state==step)
        metrics.clicks=metrics.clicks+1
        s.advance()
     elseif kind=='wait' then
        if row.op=='StartEndCredits'then
            local cr=guide.credits
            assert(guide.fade and state[guide.fade] and step.remaining==cr.pages*cr.period)
            for n=1,cr.pages do
               s.tick(cr.ramp)
               assert(state[cr.id.."-"..n] and layer[cr.id.."-"..n.."/stage-alpha-"..guide.opacitySteps])
               s.tick(cr.period-cr.ramp)
            end
            metrics.credits=metrics.credits+1
        else
            if guide.focus[row.op] then
              metrics.focused=metrics.focused+1
              assert(state[guide.focus[row.op].id] and step.remaining==guide.focus[row.op].duration)
            end
            s.tick(601)
        end
     else error(id.." unexpected "..tostring(step.reason)) end
  end
  error(id..": runaway")
end
local fresh=Progress.open(storage,"fresh",rules)
for _,test in ipairs(testCases)do
 local book=test.book
 if book.content=="PurchaseEnvironment" then
    local entry=context.environments[book.args[1]]
    assert(not Novel.allowed(book,user,context))
    local amount=user.points()
    assert(user.purchase("environments",entry,{}))
    user=load()
    assert(user.permitted("environments",entry) and user.purchase("environments",entry,{}))
    assert(amount==user.points()+entry.access.price)
    assert(Novel.allowed(book,user,context))
 elseif main[book.id] then
    assert(not Novel.allowed(book,fresh,context) and Novel.allowed(book,user,context))
 end
 for _,path in ipairs(test.paths)do runCase(book,path) end
 metrics.books=metrics.books+1
end
local function probes(fn)
 local n=0
 debug.sethook(function() n=n+100 end,"",100)
 fn()
 debug.sethook()
 return n
end
metrics.readCost=probes(function()user=load()end)
metrics.writeCost=probes(function()user.preference("window",true)end)
metrics.seenCost=probes(function()user.complete(testCases[1].book.id)end)
metrics.points=user.points()
metrics.activeFlags=#storage.test[4]
metrics.savedFields=#storage.test[9]
local fields={}
for key,value in pairs(metrics) do
    fields[#fields+1]=string.format('"%s":%d',key,value)
end
table.sort(fields)
return "{"..table.concat(fields,",").."}"

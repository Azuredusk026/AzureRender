-- A bounded cursor over one authored chapter. No executable content in Master data.
Novel = {}
local lines={Text=true,VoiceText=true,PomodoroVoiceText=true,AddTextLoop=true}
local choices={Selection=true,TutorialSelection=true}

function Novel.allowed(book,profile,context,archive)
    if not book or not book.rows or #book.rows==0 then return false,"empty" end
    local valid=false
    for _,row in ipairs(book.rows) do
        if row.text and lines[row.op] then valid=true break end
    end
    if not valid then return false,"empty" end
    -- Archive access is explicit. Automatic dialogue keeps its timing, event and progress filters.
    if archive and profile.fullAccess then return true end
    if context.timing and book.timing and book.timing~="None"
            and book.timing~=context.timing and book.timing~="GameStartAndBreak" then return false,"timing" end
    if profile.seen(book.id) then
        if context.timing and book.content and book.content~="None" and book.content~="PurchaseEnvironment"
                and (not context.condition or not context.condition(book)) then return false,"condition" end
        return true
    end
    if (book.level or 0)>profile.level() then return false,"level" end
    if profile.episodes then
        local ok,why,first=profile.episodes.allowed(book)
        if not ok then return false,why,first end
    end
    local need=book.requires
    if need and need~="" and need~="0" and need~="None" and not profile.seen(need) then return false,"chapter" end
    if book.content=="PurchaseEnvironment" then
        local view=context.environments[book.args[1]]
        if not view or not profile.permitted("environments",view) then return false,"purchase" end
    elseif book.content and book.content~="None" then
        if not context.condition or not context.condition(book) then return false,"condition" end
    end
    return true
end

local function inRange(now,raw)
    local a,b=raw:match("^(%d+)~(%d+)$")
    return a and #a==#now and #b==#now and a<=now and now<=b
end

-- Registered lines form a shuffled bag. The authored selection remains clickable
-- while the next voice is waiting or playing. Repeats never grow the saved route.
local function repeatChoice(rows,index,host)
    local start=rows[index]
    if not start or start.op~="StartTextLoop" then return end
    local a,b,show=tonumber(start.args[1]),tonumber(start.args[2]),tonumber(start.args[4])
    if not a or not b or not show or not (0<=a and a<=b and b<=600 and 0<=show and show<=600) then
        return false
    end
    local first=index
    while first>1 and rows[first-1].op=="AddTextLoop" do first=first-1 end
    if first==index then return false end
    local bag,wait,elapsed={},a,nil
    local random=host.random or math.random
    local function draw()
        if #bag==0 then
            for k=first,index-1 do bag[#bag+1]=k end
        end
        return rows[table.remove(bag,1+math.floor(random()*#bag))]
    end
    return function(state,dt,voiced)
        if voiced then return end
        if state.row then
            if not state.ready then
                elapsed=(elapsed or 0)+dt
                if elapsed>=show then state.ready=true end
            end
            if not wait then wait=a+random()*(b-a)+a end
        end
        wait=wait-dt
        if wait<=0 then
            state.row,wait=draw(),nil
            host.line(state.row)
        end
    end
end

function Novel.start(book,profile,host,restart)
    local api={book=book}
    local rows,pc=book.rows,1
    local route,used={},{}
    local resume="route/"..book.id
    local state,retry,changed=nil,nil,{}
    local function set(value)
        state=value
        api.state=value
    end
    local function errorState(reason,again)
        retry=again
        set({kind="error",reason=reason,index=pc})
    end
    local function checkpoint(value)
        changed[resume]=table.concat(route,",")
        local function save()
            if profile.saveStory(changed,book.id) then
                changed={}
                set(value)
                if value.kind=="line" then
                    local delay=host.prepare and host.prepare(value.row)
                    if delay then
                        set({kind="lead",remaining=delay,row=value.row,index=value.index})
                    else host.line(value.row) end
                end
            else errorState("save",save) end
        end
        save()
    end
    local function finish()
        changed[resume]=""
        if profile.complete(book.id,changed) then
            set({kind="done"})
        else errorState("save",finish) end
    end
    local function usedKey(row)
        if row.op=="TutorialSelection" then return row.args[2] end
    end
    local function display(row)
        if row.op=="AddTextLoop" then return false end
        if lines[row.op] and row.text then
            checkpoint({kind="line",row=row,index=pc})
            return true
        end
        if choices[row.op] then
            local options={}
            for i=pc,#rows do
                local item=rows[i]
                if item.op~=row.op then break end
                local key=usedKey(item)
                options[#options+1]={row=item,used=key and used[key] or false,index=i}
            end
            local loop=repeatChoice(rows,route[#route-1],host)
            if loop==false then errorState("loop") return true end
            checkpoint({kind="choice",choices=options,index=pc,loop=loop,ready=not loop,
                        tutorial=row.op=="TutorialSelection"})
            return true
        end
        return false
    end
    local function run()
        for _=1,128 do
            if pc==#rows+1 then finish() return end
            local row=rows[pc]
            if not row or #route>=512 then errorState("route") return end
            local op=row.op
            if op=="EndScenario" then finish() return end
            route[#route+1]=pc
            if display(row) then return end
            if op=="Jump" or op=="StartTextLoop" then pc=row.to
            elseif op=="IfBetweenDateTime" then
                pc=inRange(host.date(),row.args[1]) and row.to or row.otherwise
            elseif op=="WaitForSeconds" then
                local delay=tonumber(row.args[1])
                if not delay or delay<0 or delay>600 then errorState("duration") return end
                if delay>0 then set({kind="wait",remaining=delay,index=pc}) return end
                pc=pc+1
            else
                if op=="StartSelectOnce" then used={} end
                local cue=host.command(row,false)
                if cue then
                    cue.index=pc
                    set(cue)
                    return
                end
                pc=pc+1
            end
        end
        errorState("cycle")
    end
    function api.advance()
        if state.kind=="error" and retry then retry() return end
        if state.kind=="lead" then
            set({kind="line",row=state.row,index=pc})
            host.line(state.row,true)
            return
        end
        if state.kind~="line" and state.kind~="wait" and state.kind~="cue" then return end
        if state.finish then state.finish() end
        pc=pc+1
        run()
    end
    function api.tick(dt,voiced)
        if state.loop then state.loop(state,dt,voiced) return end
        if state.kind~="wait" and state.kind~="lead" then return end
        state.remaining=math.max(0,state.remaining-dt)
        if state.update then state.update(dt) end
        if state.remaining<=0 then api.advance() end
    end
    function api.choose(number)
        local choice=state.kind=="choice" and state.ready and state.choices[number]
        if not choice or choice.used then return false end
        local key=usedKey(choice.row)
        if key then used[key]=true end
        changed["pick/"..book.id.."/"..pc]=number
        route[#route]=choice.index
        pc=choice.row.to
        run()
        return true
    end
    local function restore(trace)
        if type(trace)~="string" or trace=="" or #trace>4096 then return false end
        local path,visited={},{}
        for part in trace:gmatch("[^,]+") do
            local i=tonumber(part)
            if not i or not rows[i] or #path>=512 then return false end
            path[#path+1]=i
        end
        if table.concat(path,",")~=trace or trace:find("[^0-9,]") then return false end
        local last=path[#path]
        if not last or not (lines[rows[last].op] and rows[last].text or choices[rows[last].op]) then return false end
        -- Validate the entire recorded path before replaying any side effects. A date
        -- may have changed since the last session, so either authored edge is valid.
        local expected=1
        for k,i in ipairs(path) do
            local row=rows[i]
            if not expected or row.op=="EndScenario" then return false end
            if choices[row.op] then
                if i<expected or (k==#path and i~=expected) then return false end
                for j=expected,i do
                    if not rows[j] or rows[j].op~=row.op then return false end
                end
                local key=usedKey(row)
                if key and k<#path then
                    if visited[key] then return false end
                    visited[key]=true
                end
                expected=row.to
            elseif expected~=i then return false
            elseif row.op=="Jump" or row.op=="StartTextLoop" then expected=row.to
            elseif row.op=="IfBetweenDateTime" then
                expected=path[k+1]==row.to and row.to or row.otherwise
            else
                if row.op=="StartSelectOnce" then visited={} end
                expected=i+1
            end
        end
        used=visited
        for k=1,#path-1 do
            local row=rows[path[k]]
            if row.op=="AddTextLoop" then
                -- No side effects until the referenced selection is active.
            elseif lines[row.op] then
                if host.continue then host.continue(row) end
            elseif not choices[row.op] then host.command(row,true) end
        end
        if host.resume then host.resume(rows[last]) end
        route,pc=path,last
        if rows[pc].op=="AddTextLoop" then
            -- A legacy save may point to a registered voice before the choice.
            pc=pc+1
            run()
            return true
        end
        return display(rows[pc])
    end
    if restart or not restore(profile.story(resume)) then run() end
    return api
end


function Novel.mouth(row)
    local args=row.args or {}
    if row.op=="VoiceText" then return tonumber(args[1])==1 end
    if row.op=="PomodoroVoiceText" then return tonumber(args[3])~=-1 end
    return (tonumber(args[3]) or 0)==0
end

-- A skip applies the pose exactly once, even if the lead-in has not expired.
local function motionCue(actor,row,args)
    local lead,tail=tonumber(args[1] or 0),tonumber(args[2] or 0)
    if tail==-1 and actor.motionSeconds then tail=actor.motionSeconds(row.body) end
    if not lead or not tail or not (lead>=0 and lead<=600 and tail>=0 and tail<=600) then
        return {kind="error",reason="duration"}
    end
    local sent=false
    local function send()
        if sent then return end
        actor.pose(row.body,row.face,row.scale,nil,row.speed,row.ease)
        sent=true
    end
    if lead==0 then send() end
    if lead+tail>0 then
        local state={kind="wait",motion=true,remaining=lead+tail,finish=send}
        state.update=function() if state.remaining<=tail+1e-8 then send() end end
        return state
    end
end

function Novel.perform(services)
    local api={date=services.date}
    local audio,actor,gear=services.audio,services.actor,services.gear
    local talking,bgm=false,nil
    local body,face,previous
    local score=audio.scoreBus
    function api.resume(row)
        if score then score.resume(services.playlist) end
        if row and choices[row.op] and previous then
            actor.pose(body,face,previous.scale,false,0,previous.ease)
            body,face,previous=nil,nil,nil
        end
    end
    function api.step(dt)
        if score then score.step(dt) end
        if gear and gear.step then gear.step(dt,actor and actor.ease) end
        if services.effects then services.effects.step(dt) end
    end
    function api.continue(row)
        previous=row
        if row.body and row.body>=0 then body=row.body end
        if row.face and row.face>=0 then face=row.face end
    end
    function api.command(row,restore)
        local op,args=row.op,row.args or {}
        if gear and gear.pulse and gear.pulse(row,restore) then return end
        if services.effects and services.effects.command(row,restore) then return end
        if op=="TalkLogOnlyPlayBGM" and not services.archive then return end
        if score and score.command(row,restore,services.playlist) then return end
        if op=="ChangeMotion" then
            if restore then api.continue(row)
            else return motionCue(actor,row,args) end
        elseif gear.costume and gear.costume(op,args[1]) then return
        elseif op=="ChangeLayout" or op=="ChangeHat" then
            if not gear.preview(args[1]) and services.layout then services.layout(args[1]) end
        elseif op=="ChangeWindowView" then
            if services.scenery then services.scenery.preview(args[1],tonumber(args[2])==1) end
        elseif op=="PlayBGM" or op=="PlayMusicServiceBGM" or (op=="TalkLogOnlyPlayBGM" and services.archive) then
            if bgm~=args[1] then
                audio.score(args[1],args[2])
                bgm=args[1]
            end
        elseif op=="ChangeVolumeBGM" then audio.scoreVolume(args[2])
        elseif op=="PlayAmbientBGM" then audio.scene(args[1],args[2])
        elseif op=="PlaySE" and not restore then audio.sound(args[1])
        elseif services.direction then
            if op=="FinishEndCredits" then
                gear.restore()
                if services.scenery then services.scenery.restore() end
            end
            if not restore then return services.direction.command(row) end
        end
    end
    local function pose(row,moving)
        if body or face then
            api.continue(row)
            actor.pose(body,face,row.scale,moving,row.speed,row.ease)
            body,face,previous=nil,nil,nil
        else actor.pose(row.body,row.face,row.scale,moving,row.speed,row.ease) end
    end
    function api.prepare(row)
        if not services.direction or row.op~="Text" then return end
        local delay=tonumber((row.args or {})[1])
        if delay and delay>0 and delay<=600 then
            pose(row,false)
            return delay
        end
    end
    function api.line(row,prepared)
        local ok=audio.say(row.text)
        talking=ok and Novel.mouth(row)
        if prepared then actor.pose(nil,nil,nil,talking)
        else pose(row,talking) end
    end
    function api.quiet()
        audio.stop("voice")
        if talking then actor.pose(nil,nil,nil,false) end
        talking=false
    end
    function api.spoken()
        if audio.playing("voice") then return true end
        if talking then actor.pose(nil,nil,nil,false) end
        talking=false
        return false
    end
    function api.stop()
        if services.effects then services.effects.stop() end
        if services.direction then services.direction.stop() end
        api.quiet()
        if score then score.stop()
        else audio.stop("direction") audio.stop("scenery") end
        audio.stop("event")
        gear.restore()
        if services.scenery then services.scenery.restore() end
        actor.release()
    end
    return api
end

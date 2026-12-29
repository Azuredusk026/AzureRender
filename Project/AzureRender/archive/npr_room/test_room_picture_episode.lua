-- Both stories run in fresh Lua states, with the edition scripts untouched.
do
    assert(type(testEnding) == "boolean")
    local target = testEnding and pictureEnding or pictureStory
    local host, state, writes, reject, labels, shown, action = {}, {}, {}, false, {}, {}, ""
    local cupDesk = "exchange-node-17948423897005101-286"
    local cupHeld = "exchange-node-17948423897005445-329"
    local dayDesk = "room-plain-mug-desk"
    local dayHeld = "room-plain-mug-held"
    local props = {[cupDesk]={visible=true},[cupHeld]={visible=false},[dayDesk]={visible=false},[dayHeld]={visible=false},["story-ambient-2063"] = {}, ["room-decoration-picture-book"] = {}, ["room-source-bears-book"] = {}}
    for _, p in pairs(props) do
        function p:set(kind, field, value)
            assert((kind == "azure.task-state" and field == "started") or (kind == "azure.renderable" and field == "visible"))
            self[field]=value
        end
        function p:get(kind, field) return self[field] end
    end
    function host:find(id) return assert(props[id]) end
    function host:read_save(key) return state[key] end
    function host:try_write_save(key, val)
        assert(key == "room-mug-cup" or key == "room-picture-book" or key == "room-unlocks" or (testEnding and key=="work-calendar"))
        writes[key] = (writes[key] or 0)+1
        if reject then return false end
        state[key] = val
        return true
    end
    function host:pressed(key) return action == key end
    function host:ui_text(id, text) labels[id] = text end
    function host:ui_visible(id, v) shown[id] = v end
    local spoken, replayed, frames, commands, anim, ended = 0, false, 0, {}, {}, 0
    local dialogue, display = {}, {}
    function dialogue:show(row)
        assert(row.command == "Text" and row.translations.ZhHans and row.voice and row.sampleRate==48000)
        spoken = spoken+1
    end
    function dialogue:update() end
    function dialogue:ready() return true end
    function dialogue:clear() end
    function display:begin(c, isLog)
        assert(c == target)
        replayed = isLog
    end
    function display:update(dt) frames=frames+1 end
    function display:finish(c, isLog, completed)
        assert(c == target and replayed == isLog and completed)
        ended=ended+1
    end
    function display:motion(row)
        assert(row.command=="Text" or row.command=="ChangeMotion")
        if row.bodyMotion >= 0 then
            assert(joinedStoryMotions[tostring(row.bodyMotion)])
            anim[row.bodyMotion] = true
        end
    end
    function display:effect(row)
        if row.command=="ChangeLayout" then
            assert(testEnding)
            assert(props[cupDesk].visible and not props[dayDesk].visible)
            assert(cupVariant(cupHeld)==cupHeld and cupVariant(cupDesk)==cupDesk)
        end
        commands[#commands+1]=row.command
    end
    local weak={canChoose=function() return false end,selection=function() return nil end}
    local language={text=function(_,strings) return strings[3] end}
    roomBookMenu = new_room_book_menu(host, weak, language, roomBookLabels)
    local progress = new_story_progress(host, room_story_chapters)
    local player = new_story_player(host, room_story_chapters, dialogue, function() return "ZhHans" end,
                                    function() return 31 end, display, {})
    local function tick(name, ready, changed)
        action=name or ""
        local active=player:update(1/60, ready~=false, changed)
        if active then roomBookMenu:close() else roomBookMenu:update(changed) end
        return active
    end
    if not testEnding then
        local groups={}
        for i=1,9 do groups[i]=room_main_groups[i] end
        state["room-unlocks"] = {1,groups,{"a"},{9}}
        assert(not tick("books-open") and not shown["picture-book-story"])
        assert(not tick("picture-book-story") and not next(writes))
        groups[10]=room_main_groups[10]
        local mainBefore=progress:nextChapter(31)
        assert(not tick("picture-book-story",false))
        assert(not tick("",true,true))
        assert(shown["picture-book-story"] and labels["picture-book-story"]:find(pictureStory.subtitle.ZhHans,1,true))
        assert(not progress:canStart(pictureStory,31,true))
        assert(tick("picture-book-story") and not replayed and not shown["books-panel"])
        assert(props["story-ambient-2063"].started and not props["room-decoration-picture-book"].visible)
        reject=true
        for i=1,4500 do
            tick()
            if writes["room-unlocks"] then break end
        end
        assert(spoken==17 and ended==0 and writes["room-unlocks"]==1 and #groups==10)
        assert(table.concat(commands," ") == "ChangeWindowView PlayBGM PlayAmbientBGM")
        for _,n in ipairs({1102,1600,1601,1602,1603}) do assert(anim[n]) end
        assert(props["story-ambient-2063"].started and not progress:canStart(pictureStory,31,true))
        reject = false
        tick("opening-story-next")
        assert(ended==1 and writes["room-unlocks"]==2 and not props["story-ambient-2063"].started)
        local saved=state["room-unlocks"]
        assert(#saved==4 and #saved[2]==11 and saved[2][11]==pictureStory.group and saved[3][1]=="a" and saved[4][1]==9)
        assert(progress:nextChapter(31)==mainBefore and not progress:canStart(pictureStory,31,false))
        assert(progress:canStart(pictureStory,31,true))
        tick("books-open")
        assert(shown["picture-book-controls"])
        tick("picture-book-on")
        assert(props["room-decoration-picture-book"].visible and writes["room-picture-book"]==1)
        assert(tick("picture-book-story") and replayed and not props["room-decoration-picture-book"].visible)
        props["room-source-bears-book"].visible = true
        for i=1,4500 do
            tick()
            if ended==2 then break end
        end
        assert(spoken==34 and ended==2 and writes["room-unlocks"]==2 and writes["room-picture-book"]==1)
        assert(props["room-decoration-picture-book"].visible and not props["room-source-bears-book"].visible)
        assert(not props["story-ambient-2063"].started and #state["room-unlocks"][2]==11)
        for _, malformed in ipairs({{2, groups}, {1,{}}, {1,{table.unpack(groups),room_main_groups[1]}}, {1,{"main_10"}}}) do
            state["room-unlocks"]=malformed
            assert(not progress:canStart(pictureStory,31,false) and not progress:complete(pictureStory))
        end
        assert(frames == 3069)
    else
        self=host
        function host:local_datetime() return "20261220233100" end
        local groups = {}
        for i=1,10 do groups[i]=room_main_groups[i] end
        state["room-unlocks"]={1,groups,{"a"},{9}}
        workCalendar = new_work_calendar(function(x) return x end)
        local ending="picture-book-ending"
        local activity="picture-book-activity"
        assert(cupVariant(cupDesk)==dayDesk and cupVariant(cupHeld)==dayHeld)
        assert(not props[cupDesk].visible and props[dayDesk].visible)
        assert(not tick("books-open") and not shown[ending] and shown[activity])
        assert(not shown["picture-book-mug"])
        tick("picture-book-mug")
        assert(not writes["room-mug-cup"])
        assert(not tick(ending) and not progress:complete(pictureEnding))
        reject=true
        assert(not tick(activity) and not workCalendar:pictureMode())
        reject=false
        assert(not tick(activity) and workCalendar:pictureMode())
        assert(not tick(ending) and not progress:complete(pictureEnding))
        groups[11]=pictureStory.group
        assert(not tick(ending) and not progress:complete(pictureEnding))
        workCalendar:advance(10799,true)
        assert(workCalendar:settle(true))
        assert(not tick("",true,true))
        assert(not shown[ending] and not tick(ending))
        workCalendar:advance(1,true)
        reject=true
        assert(not workCalendar:settle())
        assert(not tick("",true,true) and not shown[ending])
        reject=false
        assert(workCalendar:flush())
        workCalendar=new_work_calendar(function(x) return x end)
        assert(not tick("",true,true))
        assert(shown[ending] and labels[ending]:find(pictureEnding.subtitle.ZhHans,1,true))
        tick(activity)
        assert(not shown[ending] and not tick(ending))
        tick(activity)
        assert(shown[ending] and not progress:canStart(pictureEnding,31,true))
        assert(tick(ending) and not replayed and not shown["books-panel"])
        assert(props["story-ambient-2063"].started and not props["room-decoration-picture-book"].visible)
        reject=true
        for i=1,6500 do
            tick()
            if writes["room-unlocks"] then break end
        end
        assert(spoken==16 and ended==0 and writes["room-unlocks"]==1 and #groups==11)
        assert(table.concat(commands," ") == "ChangeWindowView PlayBGM ChangeLayout")
        assert(workCalendar:pictureMode() and anim[750] and anim[752])
        assert(props["story-ambient-2063"].started and not progress:canStart(pictureEnding,31,true))
        reject=false
        tick("opening-story-next")
        assert(ended==1 and writes["room-unlocks"]==2 and not props["story-ambient-2063"].started)
        local saved=state["room-unlocks"]
        assert(#saved==4 and #saved[2]==12 and saved[2][12]==pictureEnding.group and saved[3][1]=="a" and saved[4][1]==9)
        assert(not workCalendar:pictureMode())
        workCalendar=new_work_calendar(function(x) return x end)
        assert(not workCalendar:pictureMode() and not workCalendar:setPictureMode(true))
        assert(progress:canStart(pictureEnding,31,true))
        tick("books-open")
        assert(not shown[activity] and shown[ending] and shown["picture-book-mug"])
        local mug="picture-book-mug"
        local mugSlot="room-mug-cup"
        reject=true
        tick(mug)
        assert(writes[mugSlot]==1 and not state[mugSlot] and props[dayDesk].visible and not props[cupDesk].visible)
        reject=false
        tick(mug)
        assert(state[mugSlot][2]==1004001 and writes[mugSlot]==2)
        assert(not props[dayDesk].visible and props[cupDesk].visible)
        props[cupVariant(cupDesk)].visible=false
        props[cupVariant(cupHeld)].visible=true
        tick(mug)
        assert(state[mugSlot][2]==0 and writes[mugSlot]==3)
        assert(props[dayHeld].visible and not props[cupHeld].visible and not props[dayDesk].visible)
        tick(mug)
        assert(state[mugSlot][2]==1004001 and writes[mugSlot]==4)
        assert(not props[dayHeld].visible and props[cupHeld].visible and not props[cupDesk].visible)
        props[cupVariant(cupDesk)].visible=true
        props[cupVariant(cupHeld)].visible=false
        assert(tick(ending) and replayed)
        for i=1,6500 do
            tick()
            if ended==2 then break end
        end
        assert(spoken==32 and ended==2 and writes["room-unlocks"]==2)
        assert(not props["story-ambient-2063"].started and #state["room-unlocks"][2]==12)
        assert(props[cupDesk].visible and not props[dayDesk].visible and writes[mugSlot]==4)
        state[mugSlot]={2,1004001}
        tick("books-open")
        tick(mug)
        assert(not shown[mug] and props[dayDesk].visible and not props[cupDesk].visible and writes[mugSlot]==4)
        assert(frames == 3564)
    end
end

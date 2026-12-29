do
    local host, data, reject, writes = {}, {}, false, 0
    self = host
    function host:read_save(key) return data[key] end
    function host:try_write_save(key, value)
        assert(key == "work-calendar")
        if reject then return false end
        data[key] = value
        writes = writes + 1
        return true
    end
    function host:local_datetime() return "20261220193500" end
    local function reset()
        workCalendar = new_work_calendar(function(x) return x end)
        return workCalendar
    end
    local groups = {}
    for i=1,9 do groups[i]=room_main_groups[i] end
    data["room-unlocks"] = {1,groups}
    work_reward_config.readMainEpisode = function() return completed_room_main_episode(host, room_main_groups) end
    local function expect(on, xp, level, exp, points, c)
        local active, total = workCalendar:pictureMode()
        local p = workCalendar:progress()
        assert(active == on and math.abs(total-xp)<1e-6 and p[1]==level and math.abs(p[2]-exp)<1e-6 and p[3]==points,
            tostring(active).." "..total.." "..table.concat(p," "))
        if c~=nil then assert(workCalendar:completed_timer()==c) end
    end
    local slot="work-calendar"
    local w=reset()
    assert(not w:setPictureMode(true))
    assert(not data[slot] and writes==0)
    groups[10]=room_main_groups[10]
    assert(w:setPictureMode(false) and writes==0)
    reject=true
    assert(not w:setPictureMode(true) and writes==0)
    expect(false,0,1,0,0)
    reject=false
    assert(w:setPictureMode(true) and writes==1 and data[slot][1]==3)
    assert(w:setPictureMode(true) and writes==1)
    w=reset()
    expect(true,0,1,0,0,false)
    w:advance(750,false)
    assert(w:settle())
    expect(true,0,1,0,0,false)
    w:advance(10799,true)
    assert(not w:setPictureMode(false))
    reject=true
    local prev=data[slot]
    assert(not w:settle(true) and data[slot]==prev and not w:setPictureMode(false))
    expect(true,0,1,0,0,false)
    reject=false
    assert(w:flush())
    assert(data[slot][4]==0 and data[slot][5] == true)
    expect(true,10799/6,1,0,1799,true)
    assert(w:flush() and w:setTimeFor("20261220",86399))
    expect(true,10799/6,1,0,1799,true)
    w=reset()
    expect(true,10799/6,1,0,1799,true)
    w:advance(1,true)
    assert(w:settle())
    expect(true,1800,1,0,1799,true)
    w:advance(14*3600,true)
    assert(w:settle())
    expect(true,1800,1,0,8999,true)
    assert(w:setPictureMode(false))
    w=reset()
    expect(false,1800,1,0,8999,true)
    w:advance(60,true)
    assert(w:settle())
    expect(false,1800,2,9,9009,true)
    assert(w:setPictureMode(true))
    w:advance(120,true)
    assert(w:flush() and data[slot][4]==120)
    w=reset()
    assert(not w:setPictureMode(false))
    reject=true
    w:recover()
    expect(true,1800,2,9,9009,true)
    reject=false
    assert(w:flush())
    w:recover()
    expect(true,1800,2,29,9029,true)
    assert(data[slot][4]==0)
    local saved = data[slot]
    groups[11]=pictureStory.group
    groups[12]=pictureEnding.group
    w=reset()
    expect(false,1800,2,29,9029,true)
    assert(not w:setPictureMode(true))
    w:advance(300,true)
    assert(w:settle())
    expect(false,1800,2,79,9079,true)
    assert(data[slot][6][2]==false)
    groups[11],groups[12]=nil,nil
    for _,bad in ipairs({{4,{}},{3,{}},{3,{}, {1,2,3},0,true,{1,true,1801}},
            {3,{}, {1,2,3},0,true,{1,true,-1}}, {3,{}, {1,2,3},0,true,{1,1,0}},
            {3,{}, {1,2,3},0,true,{2,true,0}}, {3,{}, {1,2,3},0,"", {1,true,10}},
            {3,"!", {1,2,3},0,true,{1,true,10}}, {3,{{1,2}}, {1,2,3},0,true,{1,true,10}},
            {3,{}, {0,2,3},0,true,{1,true,10}}, {3,{}, {1,2,3},-1,true,{1,true,10}}}) do
        data[slot]=bad
        w=reset()
        local prior=writes
        assert(not w:setPictureMode(true) and not w:settle() and not w:pictureMode())
        assert(data[slot]==bad and writes==prior)
    end
    data[slot]={1,{},true}
    w=reset()
    expect(false,0,1,0,0,true)
    w:advance(60,true)
    assert(w:settle())
    assert(data[slot][1]==2 and #data[slot]==5)
    expect(false,0,2,9,10,true)
    assert(reset():setPictureMode(true))
    expect(true,0,2,9,10,true)
end

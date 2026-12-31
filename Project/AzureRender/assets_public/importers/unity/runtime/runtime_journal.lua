-- Calendar and local notepad/checklist records. Persist dated history when an active row is cleared.
Journal = {}

function Journal.time(seconds)
    local n=math.floor(seconds)
    return string.format("%02d:%02d:%02d",n//3600,n//60%60,n%60)
end

function Journal.duration(text)
    local h,m,s=text:match("^%s*(%d%d?):(%d%d):(%d%d)%s*$")
    if not h then
        h,m=text:match("^%s*(%d%d?):(%d%d)%s*$")
        s=0
    end
    if not h then return end
    h,m,s=tonumber(h),tonumber(m),tonumber(s)
    local n=h*3600+m*60+s
    if n<=86400 and m<60 and s<60 then return n end
end

function Journal.calendar(day,delta,start)
    assert(Progress.validDay(day))
    local year,month,n=tonumber(day:sub(1,4)),tonumber(day:sub(5,6)),tonumber(day:sub(7,8))
    local index=math.max(0,math.min(9999*12-1,(year-1)*12+month-1+delta))
    year,month=index//12+1,index%12+1
    local leap=year%4==0 and (year%100~=0 or year%400==0)
    local lengths={31,leap and 29 or 28,31,30,31,30,31,31,30,31,30,31}
    local previous=year-1
    local weekday=previous*365+previous//4-previous//100+previous//400+1
    for j=1,month-1 do weekday=weekday+lengths[j] end
    local prefix=string.format("%04d%02d",year,month)
    local grid={year=year,month=month,days={},selected=prefix..string.format("%02d",math.min(n,lengths[month]))}
    for i=1,42 do
        local date=i-(weekday-start)%7
        grid.days[i]=date>=1 and date<=lengths[month] and prefix..string.format("%02d",date) or ""
    end
    return grid
end

local function clone(rows)
    local out={}
    for i,v in ipairs(rows) do out[i]=v end
    return out
end

local function validText(text,limit)
    return type(text)=="string" and #text<=limit
end

local function validRow(row,kind)
    if type(row)~="table" or #row~=2 or not validText(row[1],256)
        or type(row[2])~="table" or #row[2]>1024 then return false end
    if kind=="tasks" and #row[2]>1 then return false end
    local seen={}
    for _,day in ipairs(row[2]) do
        if (not Progress.validDay(day) and not (kind=="tasks" and day=="yes")) or seen[day] then return false end
        seen[day]=true
    end
    return true
end

local function unpackRows(value,kind,limit)
    local notes=kind=="notes"
    local list,archive,revision,selected=notes and {""} or {},{},0,1
    if value==nil then return list,archive,revision,selected end
    if type(value)~="table" then return end
    if value[1]==1 and #value==2 then
        if notes then
            if not validText(value[2],8192) then return end
            list[1]=value[2]
        elseif type(value[2])=="table" and #value[2]<=limit then
            for i,row in ipairs(value[2]) do
                if type(row)~="table" or #row~=2 or type(row[2])~="string" then return end
                list[i]={row[1],row[2]=="" and {} or {row[2]}}
            end
        else return end
    elseif value[1]==2 and #value==4 and type(value[2])=="number" and math.tointeger(value[2])
        and value[2]>=1 and type(value[3])=="table" then
        list,revision=value[3],value[2]
        if notes then
            if type(value[4])~="number" or not math.tointeger(value[4]) or value[4]<1 or value[4]>#list then return end
            selected=math.tointeger(value[4])
        elseif type(value[4])=="table" and #value[4]<=1024 then archive=value[4]
        else return end
    else return end
    if #list>limit then return end
    if notes then
        for _,text in ipairs(list) do if not validText(text,8192) then return end end
    else
        for _,rows in ipairs({list,archive}) do
            for _,row in ipairs(rows) do if not validRow(row,kind) then return end end
        end
    end
    return list,archive,revision,selected
end

function Journal.open(store,slot,kind,limit)
    local raw=store:read_save(slot)
    local rows,history,revision,selected=unpackRows(raw,kind,limit)
    local api={blocked=not rows}
    if not rows then rows,history,revision,selected=unpackRows(nil,kind,limit) end
    local notes=kind=="notes"
    local function save(updated,archive,page)
        if api.blocked or #updated>limit or #archive>1024 then return false end
        local old=store:read_save(slot)
        if (revision==0 and (raw==nil and old~=nil or raw~=nil and (type(old)~="table" or old[1]~=1))) or
            (revision>0 and (type(old)~="table" or old[1]~=2 or old[2]~=revision)) then
            api.blocked=true
            return false
        end
        if not store:try_write_save(slot,{2,revision+1,updated,notes and page or archive}) then return false end
        rows,history,revision,selected=updated,archive,revision+1,page
        return true
    end
    function api.note() return rows[selected] end
    function api.size() return #rows end
    function api.index() return selected end
    function api.write(text,delta)
        if not notes or not validText(text,8192) or delta < -1 or delta>1 then return false end
        local page=math.max(1,selected+delta)
        if page==selected and text==rows[selected] then return not api.blocked end
        local updated=clone(rows)
        updated[selected]=text
        if page>#updated then updated[page]="" end
        return save(updated,history,page)
    end
    local function find(dates,day)
        for i,v in ipairs(dates) do if v==day then return i end end
    end
    function api.text(i) return rows[i] and rows[i][1] end
    function api.marked(i,day)
        if not rows[i] then return false end
        return (kind=="tasks" and #rows[i][2]>0) or find(rows[i][2],day)~=nil
    end
    function api.append(text)
        text=text:match("^%s*(.-)%s*$")
        if notes or text=="" or not validText(text,256) then return false end
        local updated=clone(rows)
        updated[#updated+1]={text,{}}
        return save(updated,history,1)
    end
    function api.toggle(i,day)
        if notes or not rows[i] or not Progress.validDay(day) then return false end
        local updated=clone(rows)
        local dates=clone(rows[i][2])
        if api.marked(i,day) then table.remove(dates,kind=="tasks" and 1 or find(dates,day))
        elseif #dates<1024 then dates[#dates+1]=day
        else return false end
        updated[i]={rows[i][1],dates}
        return save(updated,history,1)
    end
    function api.clear(day)
        if notes or not Progress.validDay(day) then return false end
        local keep,archive={},clone(history)
        for i,row in ipairs(rows) do
            if not api.marked(i,day) then keep[#keep+1]=row
            elseif row[2][1]~="yes" then archive[#archive+1]=row end
        end
        return save(keep,archive,1)
    end
    function api.on(day)
        local result={}
        for _,list in ipairs({history,rows}) do
            for _,row in ipairs(list) do
                if find(row[2],day) then result[#result+1]=row[1] end
            end
        end
        return result
    end
    return api
end

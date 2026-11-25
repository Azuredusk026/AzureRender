local wheel, cabins
local active, menu, elapsed, visit = false, false, 0, 0
local marks, cursor

local function sample(label)
    local rows = {}
    for i, node in ipairs(cabins) do
        local pos = node:get("azure.transform","translation")
        rows[i] = {pos[1],pos[2],node:get("azure.transform","rotation")[3]}
    end
    self:write_save("wheel-" .. visit .. "-" .. label,
        {elapsed,wheel:get("azure.transform","rotation")[3],rows,active})
end

local function pose()
    local angle = 360 * ((elapsed / period) % 1)
    if math.abs(angle - 360) < 1e-6 then angle = 0 end
    wheel:set("azure.transform","rotation",{0,0,angle})
    for _, node in ipairs(cabins) do node:set("azure.transform","rotation",{0,0,-angle}) end
end

function update(dt)
    if not wheel then
        wheel, cabins = assert(self:find("wheel")), {}
        for i=1,32 do cabins[i] = assert(self:find("cab-" .. i)) end
        self:ui_visible("toggle",false)
    end
    if self:pressed("menu") then
        menu = not menu
        self:ui_visible("toggle",menu)
    end
    if menu and self:pressed("toggle") then
        active = not active
        wheel:set("azure.renderable","visible",active)
        for _, node in ipairs(cabins) do node:set("azure.renderable","visible",active) end
        if not active then sample("off"); return end
        visit, elapsed, cursor = visit+1, 0, 1
        marks = {{period/4,"quarter"},{period-.25,"before"},{period,"boundary"},{period+.25,"after"}}
        pose()
        sample("start")
    elseif active then
        elapsed = elapsed + dt
        pose()
        local mark = marks[cursor]
        if mark and elapsed+1e-5 >= mark[1] then sample(mark[2]); cursor=cursor+1 end
    end
end

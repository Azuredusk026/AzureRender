local config = {
    position={0,0,0}, height=1, life=140, speed=.4, size={2,3}, rate=rate,
    rotation={{-45,-20},{-.12,.03},{90,100}}, spin={{0,0},{0,0},{0,0}},
    nodes={{"chocolate-1"},{"chocolate-2"},{"chocolate-3"}}
}
local particles, nodes
local menu, active, elapsed, visit, mark = false, false, 0, 0, 1
local marks = {{5,"drift"},{7,"expired"},{67,"respawn"}}

local function snapshot(label)
    local rows = {}
    for i, node in ipairs(nodes) do
        rows[i] = {node:get("azure.renderable","visible"),node:get("azure.transform","translation"),
                   node:get("azure.transform","rotation"),node:get("azure.transform","scale")}
    end
    self:write_save("emitter-"..visit.."-"..label, {elapsed,rows})
end

function update(dt)
    if not particles then
        particles = new_sweets_particles(self,{config})
        nodes = {}
        for i,names in ipairs(config.nodes) do nodes[i] = assert(self:find(names[1])) end
        self:ui_visible("toggle",false)
    end
    if self:pressed("menu") then
        menu = not menu
        self:ui_visible("toggle",menu)
    end
    if menu and self:pressed("toggle") then
        active = not active
        particles:show(active)
        if active then
            elapsed,visit,mark = 0,visit+1,1
            snapshot("start")
        else
            snapshot("off")
        end
    elseif active then
        elapsed = elapsed + dt
        particles:update(dt)
        if marks[mark] and elapsed+1e-6 >= marks[mark][1] then
            snapshot(marks[mark][2])
            mark = mark + 1
        end
    end
end

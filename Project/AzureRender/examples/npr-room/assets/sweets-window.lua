-- Each emitter uses the original rectangle, constant velocity and rotation-over-lifetime ranges.
function new_sweets_particles(host, emitters)
    local particles = {}
    local active = false
    local function sample(range)
        return range[1] + math.random() * (range[2] - range[1])
    end
    local function spawn(p)
        local e = p.emitter
        if p.node then p.node:set("azure.renderable", "visible", false) end
        p.node = p.variants[math.random(#p.variants)]
        p.visible = false
        p.y = e.position[2] + (math.random() - .5) * e.height
        p.rotation, p.spin = {}, {}
        for i=1,3 do
            p.rotation[i], p.spin[i] = sample(e.rotation[i]), sample(e.spin[i])
        end
        local scale = sample(e.size)
        p.node:set("azure.transform", "scale", {scale, scale, scale})
    end
    for _, e in ipairs(emitters) do
        local count = #e.nodes
        for i, names in ipairs(e.nodes) do
            local variants = {}
            for _, name in ipairs(names) do variants[#variants+1] = assert(host:find(name)) end
            particles[#particles+1] = {variants=variants, emitter=e, initialAge=(i-1)/e.rate,
                period=count/e.rate}
        end
    end
    local function pose(p)
        local t, e = p.age, p.emitter
        local visible = t < e.life
        if visible ~= p.visible then p.node:set("azure.renderable", "visible", visible); p.visible = visible end
        if visible then
            local r, v = p.rotation, p.spin
            p.node:set("azure.transform", "translation", {e.position[1], p.y, e.position[3] - e.speed*t})
            p.node:set("azure.transform", "rotation", {-(r[1]+v[1]*t), -(r[2]+v[2]*t), r[3]+v[3]*t})
        end
    end
    local system = {}
    function system:show(value)
        if active == value then return end
        active = value
        for _, p in ipairs(particles) do
            if active then
                p.age = p.initialAge
                spawn(p)
                pose(p)
            else
                p.node:set("azure.renderable", "visible", false)
                p.visible = false
            end
        end
    end
    function system:update(dt)
        if not active then return end
        for _, p in ipairs(particles) do
            p.age = p.age + dt
            if p.age >= p.period then p.age = p.age % p.period; spawn(p) end
            pose(p)
        end
    end
    return system
end

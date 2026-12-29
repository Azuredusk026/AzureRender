-- Story Document v2. Loaded through the project's librarySet in each script sandbox.
Story = {}

local function key(k)
    return type(k) == "string" and #k <= 64 and k:match("^[%w_-]+$")
end

local function bounds(x, low, high)
    return type(x) == "number" and x >= low and x <= high
end

local function level(path)
    return type(path) == "string" and path:match("^[%w_-]+:/[^:\\]+%.azurelevel$")
           and not path:find("..", 1, true)
end

local function cycle(actor, name)
    local v = actor[name]
    if not v then return end
    assert(actor.expressions[v.expression], "Invalid cast expression")
    if name == "blink" then
        assert(bounds(v.period, .001, 86400) and bounds(v.closedFor, 0, v.period), "Invalid cast blink")
    else
        local threshold = v.threshold or .018
        assert((v.period==nil or bounds(v.period, .001, 86400)) and bounds(threshold,.0001,1)
            and ((v.peak==nil and v.peakExpression==nil) or
                (bounds(v.peak, .0001, 1) and v.peak>threshold and actor.expressions[v.peakExpression])),
            "Invalid speech gate")
    end
end

-- Expand a semantic cast placement to a pose per layer. Input arrays never get mutated.
local function prepareCast(s)
    local claimed, layers = {}, {}
    for id, actor in pairs(s.cast) do
        assert(key(id) and type(actor.name) == "string" and #actor.name > 0 and s.skin.colors[actor.color],
               "Invalid cast definition")
        assert(#actor.layers > 0 and next(actor.expressions), "Empty cast group")
        for _, item in ipairs(actor.layers) do
            assert(key(item) and not claimed[item], "A layer must have exactly one actor")
            claimed[item] = id
            layers[#layers+1] = item
        end
        for name, expression in pairs(actor.expressions) do
            assert(key(name) and next(expression), "Empty expression")
            for item, variant in pairs(expression) do
                assert(claimed[item] == id and bounds(variant, 0, 32) and math.floor(variant) == variant,
                       "Invalid expression layer or variant")
            end
        end
        cycle(actor, "blink")
        cycle(actor, "mouth")
    end
    table.sort(layers)
    return layers
end

local function prepareLine(s, node, layers, themes)
    if node.speakerActor then
        assert(not node.speaker and s.cast[node.speakerActor], "Unknown or ambiguous speaker")
        local speaker = s.cast[node.speakerActor]
        node.speaker, node.speakerColor = speaker.name, speaker.color
    end
    assert(themes[node.theme or s.skin.theme], "Unknown story theme")
    local poses = {}
    node.cycles = {}
    for _, placement in ipairs(node.actors or {}) do
        local actor = assert(s.cast[placement.actor], "Unknown actor")
        local expression = assert(actor.expressions[placement.expression], "Unknown expression")
        local at = placement.offset or {0, 0}
        assert(#at == 2 and bounds(at[1], -100000, 100000) and bounds(at[2], -100000, 100000)
               and bounds(placement.opacity or 1, 0, 1) and bounds(placement.scale or 1, .01, 100),
               "Invalid actor placement")
        for _, item in ipairs(actor.layers) do
            assert(not poses[item], "Duplicate actor placement")
            poses[item] = {"pose", item, at[1], at[2], placement.opacity or 1, placement.scale or 1, expression[item] or 0}
        end
        if actor.blink or (actor.mouth and node.speakerActor == placement.actor) then
            node.cycles[#node.cycles+1] = {actor, node.speakerActor == placement.actor}
        end
    end
    node.poses = {}
    for i, item in ipairs(layers) do
        node.poses[i] = poses[item] or {"pose", item, 0, 0, 0, 1, 0}
    end
end

local function checkTimeline(node, cast)
    local actors, budget = {}, 320
    for _, place in ipairs(node.actors or {}) do actors[place.actor] = true end
    for lane, keys in pairs(node.timeline or {}) do
        assert(lane == "camera" or lane == "pose" or lane == "expression", "Unknown timeline lane")
        assert(type(keys) == "table" and #keys <= budget, "Invalid timeline key count")
        budget = budget - #keys
        local previous, used = -1, {}
        for _, k in ipairs(keys) do
            assert(bounds(k.time, 0, 86400) and k.time >= previous, "Unordered timeline keys")
            if k.time > previous then used = {} end
            previous = k.time
            local id = k.actor or ""
            assert((lane == "camera" and not k.actor) or (lane ~= "camera" and actors[id]),
                   "Unknown timeline actor")
            assert(not used[id], "Repeated timeline key")
            used[id] = true
            if lane == "expression" then
                assert(cast[id].expressions[k.expression], "Unknown expression key")
            else
                assert(#k.offset == 2 and bounds(k.offset[1],-100000,100000) and bounds(k.offset[2],-100000,100000),
                       "Invalid motion key")
                assert(k.ease == nil or k.ease == "hold" or k.ease == "linear" or k.ease == "smooth", "Unknown interpolation")
                if lane == "pose" then
                    assert(bounds(k.scale,.01,100) and bounds(k.opacity,0,1), "Invalid pose key")
                end
            end
        end
    end
    if node.timeline and node.timeline.camera and #node.timeline.camera > 0 then
        for _, span in ipairs(node.tracks or {}) do assert(span.from[1] ~= "camera", "Ambiguous camera animation") end
    end
end

local function span(keys, actor, seconds)
    local a
    for _, k in ipairs(keys or {}) do
        if k.actor == actor then
            if k.time <= seconds then a = k
            elseif not a or k.ease == "hold" then return a, a, 0
            else
                local t = (seconds - a.time) / (k.time - a.time)
                if k.ease == "smooth" then t = t*t*(3-2*t) end
                return a, k, t
            end
        end
    end
    return a, a, 0
end

local function mix(a, b, t) return a + (b-a)*t end

-- Explicit expressions hold the entire actor, including the eye and mouth
-- layers. Automatic cycles resume on the next line with no expression key.
function Story.sampleTimeline(s, node, rows, indices, seconds)
    local data = node.timeline
    if not data then return end
    local a, b, t = span(data.camera, nil, seconds)
    if a then
        rows[indices.camera or (#rows+1)] = {"camera", mix(a.offset[1], b.offset[1], t), mix(a.offset[2], b.offset[2], t)}
    end
    for _, placement in ipairs(node.actors or {}) do
        local id = placement.actor
        local actor = s.cast[id]
        local p, q, f = span(data.pose, id, seconds)
        local face = span(data.expression, id, seconds)
        for _, layer in ipairs(actor.layers) do
            local row = rows[indices["pose:"..layer]]
            if p then
                row[3], row[4] = mix(p.offset[1], q.offset[1], f), mix(p.offset[2], q.offset[2], f)
                row[5], row[6] = mix(p.opacity, q.opacity, f), mix(p.scale, q.scale, f)
            end
            if face then row[7] = actor.expressions[face.expression][layer] or 0 end
        end
    end
end

-- Skin boxes use viewport fractions. Cast framing is evaluated by the same
-- native transaction as poses, regions and the two transition plates.
local targets = {dialog="vn-plate", choices="choices", save="vn-save", load="vn-load"}
local function rectangle(r)
    assert(type(r)=="table" and #r==4 and bounds(r[1],0,1) and bounds(r[2],0,1) and
           bounds(r[3],.001,1) and bounds(r[4],.001,1) and r[1]+r[3]<=1.000001 and
           r[2]+r[4]<=1.000001, "Invalid normalized layout rectangle")
    return r
end

local function prepareLayout(s,layers)
    local layout = s.skin.layout or {}
    local names, used, boxes = layout.targets or {}, {}, layout.boxes or {}
    for name in pairs(names) do assert(targets[name],"Unknown UI layout target") end
    assert(layout.fontScale==nil or bounds(layout.fontScale,.25,4),"Invalid dialogue font scale")
    assert(layout.panelOpacity==nil or bounds(layout.panelOpacity,0,1),"Invalid panel opacity")
    s.uiBoxes, s.uiTargets = {}, {}
    for name, fallback in pairs(targets) do
        local id = names[name] or fallback
        assert(key(id) and not used[id],"Invalid or repeated UI layout target")
        used[id]=true
        s.uiTargets[name]=id
    end
    for role, box in pairs(boxes) do
        assert(role=="actors" or targets[role],"Invalid layout role")
        rectangle(box)
        if targets[role] then s.uiBoxes[s.uiTargets[role]]=box end
    end
    local reference = rectangle(layout.actorReference or {.25,0,.5,1})
    local actor = boxes.actors
    s.castFrame = nil
    if actor and #layers>0 then
        for i=1,4 do
            if reference[i]~=actor[i] then s.castFrame={"frame",layers,reference,actor}; break end
        end
    end
end

function Story.layout(s)
    for id, rect in pairs(s.uiBoxes) do self:ui_box(id,rect) end
    local layout=s.skin.layout
    if layout and layout.fontScale then self:ui_style_factor("vn-text","font-scale",layout.fontScale) end
    if layout and layout.panelOpacity then
        self:ui_style_factor(s.uiTargets.dialog,"background-opacity",layout.panelOpacity)
    end
end

function Story.prepare(s)
    local skin, themes = s.skin, {}
    assert(key(skin.root) and type(skin.ui) == "string" and skin.ui:match("%.rml$"), "Invalid story skin")
    for _, name in ipairs(skin.themes) do
        assert(key(name) and not themes[name], "Invalid or repeated theme")
        themes[name] = true
    end
    assert(themes[skin.theme], "Missing default theme")
    for id, color in pairs(skin.colors) do
        assert(key(id) and type(color) == "string" and color:match("^#%x%x%x%x%x%x$"), "Invalid nameplate color")
    end
    local chapters, fragments, membership = {}, {}, {}
    for _, chapter in ipairs(s.chapters) do
        assert(key(chapter.id) and not chapters[chapter.id] and #chapter.scenes > 0 and #chapter.title > 0, "Invalid chapter")
        chapters[chapter.id] = true
        for _, fragment in ipairs(chapter.scenes) do
            assert(key(fragment.id) and not fragments[fragment.id] and #fragment.nodes > 0 and #fragment.title > 0, "Invalid fragment")
            fragments[fragment.id] = true
            for _, id in ipairs(fragment.nodes) do
                assert(not membership[id], "Node occurs in multiple fragments")
                membership[id] = chapter
            end
        end
    end
    local layers = prepareCast(s)
    prepareLayout(s,layers)
    local function target(v)
        if v.link then assert(not v.next and s.links and s.links[v.link], "Unknown or ambiguous story link") end
    end
    for _, node in ipairs(s.nodes) do
        assert(membership[node.id], "Missing or repeated node in story outline")
        node.chapter, node.chapterId = membership[node.id].title, membership[node.id].id
        membership[node.id] = nil
        target(node)
        for _, choice in ipairs(node.choices or {}) do target(choice) end
        prepareLine(s, node, layers, themes)
        checkTimeline(node, s.cast)
    end
    assert(not next(membership), "Unknown outline node")
end

function Story.face(node, rows, indices, seconds, speaking, rms)
    local function apply(actor, expression)
        for item, variant in pairs(actor.expressions[expression]) do
            rows[indices["pose:" .. item]][7] = variant
        end
    end
    for _, entry in ipairs(node.cycles) do
        local actor = entry[1]
        local m, b = actor.mouth, actor.blink
        if m and entry[2] then
            if rms~=nil then
                if m.peak and rms>=m.peak then apply(actor,m.peakExpression)
                elseif rms>=(m.threshold or .018) then apply(actor,m.expression) end
            elseif speaking and m.period and seconds % m.period >= .5 * m.period then
                apply(actor,m.expression)
            end
        end
        if b and seconds % b.period >= b.period - b.closedFor then apply(actor, b.expression) end
    end
end

function Story.style(s, node, shown)
    local function change(id, prefix, token)
        local previous = shown[prefix]
        if previous == token then return end
        if previous then self:ui_class(id, prefix .. previous, false) end
        if token then self:ui_class(id, prefix .. token, true) end
        shown[prefix] = token
    end
    change(s.skin.root, "vn-theme-", node.theme or s.skin.theme)
    change("vn-speaker", "vn-color-", node.speakerColor)
end

-- Only the manifest supplies level paths. Saves can select a declared link but cannot supply a path.
local function slot(s)
    local id = (s.saveSlot or "visual-novel") .. "-link"
    assert(#id <= 64, "Story link slot is too long")
    return id
end

function Story.validateLinks(s, nodes)
    for id, route in pairs(s.links or {}) do
        assert(key(id) and level(route.level) and level(route.returnLevel) and nodes[route.resume], "Invalid story link")
        slot(s)
    end
end

local function pack(s, vars)
    local names, pairsArray = {}, {}
    for k in pairs(s.variables or {}) do names[#names+1] = k end
    table.sort(names)
    for i, k in ipairs(names) do
        if type(vars[k]) ~= type(s.variables[k]) then return nil end
        pairsArray[i] = {k, vars[k]}
    end
    return pairsArray
end

local function transfer(s, id, phase, vars)
    local link = s.links[id]
    local entries = pack(s, vars)
    if not entries or not self:try_write_save(slot(s), {1, s.id, s.revision, phase, id, entries}) then return false end
    self:load_level(phase == "out" and link.level or link.returnLevel)
    return true
end

local function receive(s, phase)
    if not s.links or not next(s.links) then return end
    local value = self:read_save(slot(s))
    if type(value) ~= "table" or #value ~= 6 or value[1] ~= 1 or value[2] ~= s.id or value[3] ~= s.revision
       or value[4] ~= phase or not s.links[value[5]] or type(value[6]) ~= "table" then return end
    local vars = {}
    for _, pair in ipairs(value[6]) do
        if type(pair) ~= "table" or #pair ~= 2 or vars[pair[1]] ~= nil or not s.variables
           or type(s.variables[pair[1]]) ~= type(pair[2]) then return end
        vars[pair[1]] = pair[2]
    end
    if not pack(s, vars) then return end
    return value[5], vars
end

function Story.leave(s, id, vars)
    return transfer(s, id, "out", vars)
end

function Story.arrive(s)
    return receive(s, "out")
end

function Story.finish(s, id, vars)
    local active = receive(s, "out")
    if not active or id ~= active then return false end
    return transfer(s, id, "return", vars)
end

function Story.resume(s)
    local id, vars = receive(s, "return")
    if id and self:try_write_save(slot(s), {1, s.id, s.revision, "idle"}) then return s.links[id].resume, vars end
end

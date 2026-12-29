local function compare(original, compact)
    local leaves, indices = 0, 0
    local function check(a, b)
        assert(type(a) == type(b))
        if type(a) ~= "table" then
            assert(a == b)
            leaves = leaves + 1
            return
        end
        assert(#a == #b)
        for key, value in pairs(a) do
            if type(key) == "number" then indices = indices + 1 end
            check(value, b[key])
        end
        for key in pairs(b) do assert(a[key] ~= nil) end
    end
    check(original, compact)
    return leaves, indices
end

local function isolatedFaces(original, compact, output)
    local function fakeHost()
        local writes, nodes = {}, {}
        local host = {}
        function host:find(id)
            if not nodes[id] then
                nodes[id] = {
                    set = function(_, component, field, pose)
                        assert(component == "azure.animator" and field == "expression")
                        writes[id] = pose
                    end,
                }
            end
            return nodes[id]
        end
        return host, writes
    end
    local firstHost, firstWrites = fakeHost()
    local secondHost, secondWrites = fakeHost()
    local sourceHost, sourceWrites = fakeHost()
    local idleHost, idleWrites = fakeHost()
    local source = new_story_face(sourceHost, original)
    local first = new_story_face(firstHost, compact)
    local second = new_story_face(secondHost, compact)
    local idle = new_story_face(idleHost, original)
    local chapter = {category = 1, commands = {}}
    source:begin(chapter, false)
    first:begin(chapter, false)
    second:begin(chapter, false)
    idle:begin(chapter, false)
    local differs = false
    local count, orderedIndices = compare(original, compact)
    for i = 1, 60 do
        if i == 1 then
            local cue = {faceMotion = 5, look = {ease = 0, scale = 1.4, seconds = 1}}
            source:expression(cue)
            first:expression(cue)
            source:voice(true)
            first:voice(true)
        end
        source:update(1 / 60)
        first:update(1 / 60)
        second:update(1 / 60)
        idle:update(1 / 60)
        for node, pose in pairs(sourceWrites) do assert(firstWrites[node] == pose, node) end
        for node, pose in pairs(firstWrites) do assert(sourceWrites[node] == pose, node) end
        for node, pose in pairs(secondWrites) do assert(idleWrites[node] == pose, node) end
        for node, pose in pairs(idleWrites) do assert(secondWrites[node] == pose, node) end
        for node, pose in pairs(firstWrites) do
            if pose ~= secondWrites[node] then differs = true end
        end
    end
    assert(next(firstWrites) and differs)
    local after, afterIndices = compare(original, compact)
    assert(after == count and afterIndices == orderedIndices)
    output:write(tostring(count), "\t", tostring(orderedIndices), "\t60\n")
end

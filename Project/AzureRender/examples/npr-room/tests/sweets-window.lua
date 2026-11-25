local objects = {}
local host = {find=function(_, name)
    local node = {set=function(n, _, key, value) n[key] = value end}
    objects[name] = node
    return node
end}
local cfg = {position={2,3,4}, height=0, size={2,2}, rate=.5, life=3, speed=.4,
             rotation={{0,0},{0,0},{0,0}}, spin={{0,0},{0,0},{1,1}}, nodes={{"first"},{"second"}}}
local system = new_sweets_particles(host,{cfg})
system:show(true)
assert(objects.first.visible and objects.second.visible)
assert(objects.first.translation[3] == 4 and objects.first.scale[1] == 2)
system:update(1.25)
assert(objects.first.rotation[3] == 1.25 and objects.first.translation[3] == 3.5)
assert(not objects.second.visible)
system:update(1)
assert(objects.second.visible and objects.second.rotation[3] == .25)
system:show(false)
assert(not objects.first.visible and not objects.second.visible)
system:show(true)
assert(objects.first.visible and objects.first.translation[3] == 4)

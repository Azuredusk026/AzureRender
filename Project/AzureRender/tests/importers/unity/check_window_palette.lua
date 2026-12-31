-- Time and story previews own a single selected palette entry.
dofile("assets_public/importers/unity/runtime/runtime_scenery.lua")
local nodes={}
local function find(id)
    if not nodes[id] then
        local node={}
        function node:set(_,key,value) self[key]=value end
        nodes[id]=node
    end
    return nodes[id]
end
local profile={permitted=function() return true end,preferences=function() return true end,
    preference=function() return true end,get=function(_,fallback) return fallback end}
local planet={key="Planet",window=3}
local view={lighting={selector="lights",targets={noon={index=0},dusk={index=1}}},
    skyViews={selector="sky",targets={Clear=0,Evening=1,Planet=2},initial=0},
    scenery={periods={Clear="noon",Evening="dusk"},periodSurfaces={Planet={
        noon={id="sunlit",index=0},dusk={id="dim",index=1}}}}}
local api=Scenery.open(view,{environments={{key="Clear"},{key="Evening"},planet}},profile,{},find,function() end)
assert(api.select(planet,false) and nodes.sunlit.visible and not find("dim").visible)
assert(api.period("dusk") and nodes.dim.visible and not nodes.sunlit.visible)
assert(api.preview("Planet",true) and nodes.dim.visible)
assert(api.preview("Clear",true) and nodes.sunlit.visible and not nodes.dim.visible)
assert(api.preview("Planet",false) and not nodes.sunlit.visible and not nodes.dim.visible)
api.restore()
assert(nodes.dim.visible and not nodes.sunlit.visible)
assert(api.select(planet,false) and not nodes.dim.visible)

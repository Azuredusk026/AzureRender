dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_preferences.lua")
local values, writable = {}, true
local store = {}
function store:read_save(name) return values[name] end
function store:try_write_save(name, data)
    if writable then values[name] = data end
    return writable
end
local registry = {windows={}, sampling={}}
function registry:set(kind, field, value) self[kind][field] = value end
local spec = {
    {id="quality", initial=-1, slot="render-quality", choices={-1,0,1,2}},
    {id="language", initial="en", choices={"ja","en","pt-BR"}, change="locale"},
    {id="resolution", initial=0, choices={0,1,2,3}, target="windows", field="resolution", pending=true},
    {id="frames", initial=24, lo=10, hi=250, step=1, target="windows", field="inactiveFrameRate"},
    {id="scale", initial=100, lo=35, hi=100, step=5, target="sampling", field="scalePercent"},
    {id="day", initial=0, choices={0,1,2,3,4,5,6}},
    {id="sync", initial=false, choices={false,true}, target="windows", field="vsync"}}
local function open()
    local p = Progress.open(store, "account", {thresholds={5},after=100})
    return Preferences.bind(p, store, spec, registry, function(key,v) registry[key] = v end)
end
local settings = open()
assert(settings.get("frames")==24 and registry.windows.vsync==false and registry.locale=="en")
assert(not registry.windows.pending)
assert(settings.change("language", 1) and registry.locale=="pt-BR")
assert(settings.change("sync",1) and registry.windows.vsync==true)
assert(settings.set("frames",250) and not settings.set("frames",251))
assert(not settings.set("frames","10"))
assert(settings.change("day",-1) and settings.get("day")==6)
assert(settings.set("resolution",1) and registry.windows.pending)
assert(settings.change("scale",-1) and registry.sampling.scalePercent==95)
assert(settings.set("quality",2))
assert(values["render-quality"][1] == 1 and values["render-quality"][2]==2)
writable=false
assert(not settings.set("resolution",2))
assert(not settings.set("quality",1))
assert(registry.windows.resolution==1 and settings.get("quality")==2)
registry.windows={}
local other = open()
assert(other.get("language")=="pt-BR" and other.get("day")==6)
assert(other.get("quality")==2 and registry.windows.pending and registry.windows.resolution==1)
assert(registry.windows.inactiveFrameRate==250 and other.get("sync")==true)
writable=true
values["render-quality"]={2,1}
other = open()
assert(not other.set("quality",0) and values["render-quality"][1]==2)
assert(other.set("sync",false) and not registry.windows.vsync)

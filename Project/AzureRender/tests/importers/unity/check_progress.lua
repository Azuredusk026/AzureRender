-- Run from the engine root with Lua 5.4. Recreate the service after each committed operation.
dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
local store, writable = {}, true
local driver = {}
function driver:read_save(key) return store[key] end
function driver:try_write_save(key, list)
    if not writable then return false end
    local function copy(v)
        if type(v) ~= "table" then
            assert(type(v) == "number" or type(v) == "string" or type(v) == "boolean")
            return v
        end
        local t = {}
        for k, child in pairs(v) do
            assert(type(k) == "number" and k > 0 and k <= #v and k <= 1024)
            t[k] = copy(child)
        end
        return t
    end
    store[key] = copy(list)
    return true
end

local rules = {thresholds = {1, 15, 14}, after = 30,
               xp = {minutes = 1, award = 10, hours = 1},
               points = {minutes = 2, award = 9, hours = 1}}
local function fresh() return Progress.open(driver, "journal", rules) end
local service = fresh()
local skin = {key = "sky", slot = 2, access = {kind = "purchase", price = 9}}
local scene = {key = "sky", access = {kind = "story", chapter = "bridge"}}
assert(service.level() == 1 and service.points() == 0)
assert(not service.purchase("skins", skin))
assert(not service.permitted("environments", scene))
assert(not service.equip(skin))
service.tick("20280228", 90)
assert(service.checkpoint())
service = fresh()
assert(service.work("20280228") == 90 and service.pending() == 90)
service.tick("20280229", 30)
writable = false
assert(not service.settle())
assert(service.points() == 0 and fresh().pending() == 90)
writable = true
assert(service.settle())
service = fresh()
assert(service.work("20280229") == 30 and service.total() == 120)
assert(service.level() == 3 and service.xp() == 4 and service.points() == 9)
assert(service.settle() and service.points() == 9)
writable = false
assert(not service.purchase("skins", skin))
assert(service.points() == 9 and not service.permitted("skins", skin))
writable = true
assert(service.purchase("skins", skin) and service.points() == 0)
assert(service.equip(skin))
assert(not service.permitted("environments", scene))
assert(service.complete("bridge") and service.permitted("environments", scene))
assert(service.preference("theme", "dawn"))
service = fresh()
assert(service.selected(2) == "sky" and service.get("theme") == "dawn")
assert(service.permitted("skins", skin) and service.permitted("environments", scene))
assert(service.purchase("skins", skin) and service.points() == 0)
service.tick("20280301", 7200)
assert(service.settle() and service.points() == 270 and service.total() == 7320)
assert(service.revise("20280301", 0) and service.points() == 270 and service.total() == 120)
local locked = {99, 0}
store.journal = locked
service = fresh()
assert(service.blocked and not service.preference("theme", "new") and store.journal == locked)
store.journal = {1, 1, {1, -1}}
assert(fresh().blocked)
store.journal = nil
service = fresh()
service.tick("20280430", 1)
assert(service.settle() and service.level() == 2 and service.points() == 0)
assert(not service.revise("20280230", 10))
assert(not service.permitted("skins", {key = "lost", access = {kind = "unrecognized"}}))

-- Completed locations no longer consume a story entry. Other empty strings
-- and partial routes are user data and are preserved across transactions.
store.journal=nil
service=fresh()
assert(service.saveStory({["route/active"]="1,5",["route/old"]="1,2",["other"]=""}))
writable=false
assert(not service.complete("old",{["route/old"]=""}))
assert(service.story("route/old")=="1,2")
writable=true
assert(service.complete("old",{["route/old"]="",["pick/old/2"]=4}))
service=fresh()
assert(service.seen("old") and service.story("route/old")==nil)
assert(service.story("route/active")=="1,5" and service.story("pick/old/2")==4 and service.story("other")=="")
local legacy=store.journal
table.insert(legacy[9],{"route/old",""})
local revision=legacy[2]
service=fresh()
assert(service.story("route/old")==nil and service.seen("old"))
assert(store.journal==legacy and store.journal[2]==revision and #legacy[9]==4)
assert(service.preference("test",true) and #store.journal[9]==3)
local migrated=store.journal
table.insert(migrated[9],{"route/bad",""})
table.insert(migrated[9],{"route/bad","1"})
assert(fresh().blocked)

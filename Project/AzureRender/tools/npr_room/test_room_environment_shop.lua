-- Exercise the controller installed in the local project, with simulated storage failures.
local releases, calls, slots, failures = {}, {}, {}, {}
local actions, visible, messages, classes, nodes = {}, {}, {}, {}, {}
local now, fx = "20261225190000", 0
local host, initializing, attempts = {}, true, 0
self = host

function host:local_datetime() return now end
function host:read_save(key) return slots[key] end
function host:try_write_save(key, data)
    assert(not initializing, "conditional writes are forbidden during staged initialization")
    if key == "room-first-points" then attempts = attempts + 1 end
    if failures[key] then return false end
    slots[key] = data
    calls[key] = (calls[key] or 0) + 1
    return true
end
function host:find(key)
    if not nodes[key] then
        nodes[key] = {
            set = function(_, _, prop, value) releases[key .. ":" .. prop] = value end,
            get = function(_, _, prop) return releases[key .. ":" .. prop] end,
            try_audio_play = function() assert(key == "room-buy-item"); fx = fx + 1; return false end,
            audio_play = function() releases[key] = true end
        }
    end
    return nodes[key]
end
function host:ui_visible(key, flag) visible[key] = flag end
function host:ui_text(key, text) messages[key] = text end
function host:ui_class(key, name, value) classes[key .. ":" .. name] = value end
function host:ui_reset_scroll() end
function host:ui_focus() end
function host:pressed(key) return actions[key] or false end

local function click(key)
    actions[key] = true
    update(1/60)
    actions[key] = nil
    update(1/60)
end
local function grid(id) return "room-select-window-reference-window-" .. id end
local confirm, cancel = "ambient-purchase-confirm", "ambient-purchase-cancel"
local buy, choice = "room-purchases", "room-window-selection"
local work = {3, {}, {31, 0, 3999}, 0, false, {1,true,650}}
slots["work-calendar"], slots["room-language"] = work, {1,3}
failures["room-first-points"] = true
init()
initializing = false
assert(attempts == 0 and not slots["room-first-points"])
update(1/60)
update(1/60)
assert(attempts == 1 and not slots["room-first-points"])
failures["room-first-points"] = nil
click("ambient-toggle")
click("room-window-options-toggle")
assert(calls["room-first-points"] == 1 and slots["room-first-points"][2] == 10000)
click(grid(23))
assert(visible["ambient-purchase"] and not visible[confirm] and not slots[buy])
assert(messages["ambient-purchase-balance"]:find("13999", 1, true))
click(confirm)
assert(not slots[buy] and not slots[choice])
click(cancel)
assert(not visible["ambient-purchase"])
work[3][3] = 41000
click(grid(23))
assert(visible[confirm])
click("ambient-select-1")
click(confirm)
assert(not slots[buy] and not slots[choice])
click(grid(23))
failures[buy] = true
click(confirm)
assert(visible[confirm] and not slots[buy] and not slots[choice] and fx == 0)
failures[buy], failures[choice] = nil, true
click(confirm)
assert(calls[buy] == 1 and not slots[choice] and fx == 1)
failures[choice] = nil
click(grid(23))
assert(calls[buy] == 1 and slots[choice][2] == "reference-window-23")
local purchases = {{20,"City",14000},{21,"Jellyfish",14000},{24,"Tulip",1000},
                   {25,"FerrisWheel",1000},{26,"FreshGreenery",1000},{28,"Horizon",6000}}
for i,item in ipairs(purchases) do
    click(grid(item[1]))
    assert(visible[confirm])
    click(confirm)
    local count = i+1
    assert(#slots[buy][2] == count and slots[buy][2][count][1] == item[2])
    assert(slots[buy][2][count][2] == item[3] and fx == count)
    assert(slots[choice][2] == "reference-window-" .. item[1])
    click(grid(item[1]))
    assert(not visible["ambient-purchase"] and calls[buy] == count)
end
assert(wallet:balance() == 0 and not slots.ambient and work[3][3] == 41000)
assert(calls["room-first-points"] == 1 and not calls["work-calendar"])
for _,id in ipairs({25,26,29}) do
    click("ambient-select-" .. id)
    assert(not visible["ambient-purchase"] and visible["ambient-mute"])
    click("ambient-mute")
    assert(releases["room-ambient-" .. id] and calls[buy] == 7)
end
click("room-window-options-close")
click("ambient-toggle")
click("ambient-toggle")
click("room-window-options-toggle")
assert(wallet:balance() == 0 and calls["room-first-points"] == 1)
assert(not visible[grid(22)] and not visible["ambient-select-28"])
local previous = slots[choice]
click(grid(0))
assert(not visible[confirm] and slots[choice] == previous)
slots["room-unlocks"] = {1,{"main_07"}, {}, {}}
click(grid(0))
assert(slots[choice][2] == "reference-window-0" and calls[buy] == 7)
local city = host:find("window-city-8472")
city:set("azure.task-state", "started", true)
city:set("azure.renderable", "visible", true)
update(1/60)
assert(city:get("azure.renderable", "visible"))
city:set("azure.task-state", "started", false)
update(1/60)
assert(not city:get("azure.renderable", "visible"))

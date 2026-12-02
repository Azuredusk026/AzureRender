local available, purchased, reject = false, false, false
local save, visible, writes = nil, nil, 0
local node, host = {}, {}
function node:set(kind, key, value)
    assert(kind == "azure.renderable" and key == "visible")
    visible = value
end
function host:find(name) assert(name == "city-node"); return node end
function host:read_save(name) assert(name == "room-windows"); return save end
function host:try_write_save(name, value)
    assert(name == "room-windows")
    writes = writes + 1
    if reject then return false end
    save = value
    return true
end
local function reopen()
    return new_room_window(host, "City", "city-node", function() return available end,
                           function() return purchased end)
end
local city = reopen()
assert(not visible and not city:active())
assert(not city:set(true) and writes == 0)
available, purchased = true, true
city:restore()
assert(visible and city:active() and writes == 0)
reject = true
assert(not city:set(false) and visible and not save and writes == 1)
reject = false
assert(city:set(false) and not visible and not city:active() and writes == 2)
assert(save[2][1][1] == "City" and save[2][1][2] == false)
city = reopen()
assert(not visible and not city:active())
assert(city:set(true) and visible)
save = {2, {}}
assert(not city:set(false) and visible and save[1] == 2)
save = nil
local activated
local grouped = new_room_window(host, "ValentineSweets", function(value) activated=value end,
    function() return true end, function() return false end)
assert(not activated and grouped:set(true) and activated)


-- The exclusive catalog and the original individual-window controller use separate save slots.
do
    assert(type(new_room_window_catalog) == "function", "window catalog entry is missing")
    local slot = "room-window-selection"
    local save, reject, available = nil, false, true
    local rendered = {rain = true}
    local writes = 0
    local catalogHost = {}
    function catalogHost:find(id)
        assert(id == "sky" or id == "coast" or id == "coast-detail")
        return {set = function(_, kind, key, value)
            assert(kind == "azure.renderable" and key == "visible")
            rendered[id] = value
        end}
    end
    function catalogHost:read_save(name)
        assert(name == slot)
        return save
    end
    function catalogHost:try_write_save(name, value)
        assert(name == slot)
        writes = writes + 1
        if reject then return false end
        save = value
        return true
    end
    local function reopen()
        return new_room_window_catalog(catalogHost, slot, {
            {id = "open-sky", nodes = {"sky"}},
            {id = "coastal-horizon", nodes = {"coast", "coast-detail"}, available = function() return available end},
        })
    end
    local function expect(active)
        local coast = active == "coastal-horizon"
        assert(rendered.sky == (not coast) and rendered.coast == coast and rendered["coast-detail"] == coast)
        assert(rendered.rain == true)
    end
    local catalog = reopen()
    expect("open-sky")
    assert(catalog:active() == "open-sky" and writes == 0)
    assert(catalog:cycle() and save[1] == 1 and save[2] == "coastal-horizon")
    expect("coastal-horizon")
    reject = true
    assert(not catalog:cycle() and writes == 2)
    expect("coastal-horizon")
    reject = false
    catalog = reopen()
    expect("coastal-horizon")
    assert(not catalog:select("unknown") and writes == 2)
    available = false
    catalog:restore()
    expect("open-sky")
    assert(not catalog:select("coastal-horizon") and save[2] == "coastal-horizon")
    available = true
    save = {1, "retired-view"}
    catalog = reopen()
    expect("open-sky")
    assert(catalog:select("coastal-horizon") and save[2] == "coastal-horizon")
    save = {2, "coastal-horizon"}
    catalog = reopen()
    expect("open-sky")
    assert(not catalog:cycle() and save[1] == 2)
end

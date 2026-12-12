local saved, classes, captions = {["room-sky"] = {1, "Day"}}, {}, {}
local action, failure, blocked
local current, refreshCount = "view-a", 0
local host = {}
function host:pressed(id) return id == action end
function host:read_save(id) return saved[id] end
function host:try_write_save(id, value)
    if id == failure then return false end
    saved[id] = value
    return true
end
function host:ui_text(id, value) captions[id] = value end
function host:ui_class(id, name, value) classes[id .. "." .. name] = value end
local catalog = {}
function catalog:active() return current end
function catalog:select(id)
    if id ~= "view-a" and id ~= "view-b" then return false end
    current = id
    return true
end
local access = {}
function access:refresh() end
function access:state(id) return blocked == id and "locked" or "open" end
local rows = {{volume = 20, muted = false}, {volume = 75, muted = true}}
local applied = {}
local update = newEnvironmentPresets(host, 5, catalog, access, {{0}, {7}}, rows, {[0] = 1, [7] = 2},
    function() return 3 end, function(index) applied[index] = true end,
    function() refreshCount = refreshCount + 1 end)
local function click(id)
    action = id
    update(false, false)
    action = nil
end
update(true, false)
click("ambient-preset-1")
assert(captions["ambient-status"] == "空白预设")
for i = 1, 5 do
    click("ambient-store")
    click("ambient-preset-" .. i)
    assert(classes["ambient-preset-" .. i .. ".filled"])
    assert(saved["environment-preset-" .. i][3][1][1] == 0)
end
update(false, true)
assert(not classes["ambient-preset-5.selected"])
current = "view-b"
rows[1].volume, rows[2].muted = 0, false
saved["room-sky"] = {1, "Night"}
for _, id in ipairs({"room-sky", "ambient"}) do
    failure = id
    click("ambient-preset-2")
    assert(current == "view-b" and saved["room-sky"][2] == "Night")
    assert(rows[1].volume == 0 and refreshCount == 0)
end
failure, blocked = nil, 0
click("ambient-preset-2")
assert(not applied[1] and current == "view-b")
blocked = nil
click("ambient-preset-2")
assert(current == "view-a" and saved["room-sky"][2] == "Day")
assert(applied[1] and applied[2] and refreshCount == 1)
assert(rows[1].volume == 20 and not rows[1].muted and rows[2].volume == 75 and rows[2].muted)
assert(saved.ambient[2][2][1] == 7)
saved["environment-preset-3"] = {2, "future"}
click("ambient-store")
click("ambient-preset-3")
assert(saved["environment-preset-3"][1] == 2 and captions["ambient-status"] == "保存失败")
saved["environment-preset-4"] = {1, "view-b", {{0, 80, false}, {0, 50, false}}, "Day"}
click("ambient-preset-4")
assert(current == "view-a" and refreshCount == 1)

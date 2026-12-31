-- Run from the AzureRender root with Lua 5.4.
local storage, fields, text, classes = {}, {}, {}, {}
local today, writable = "20280228102005", true
datasets = {canvas = {locale = "en", panels = {groups = {"main"}, hide = "eye", messages = {
    saved = {en = "saved"}, session = {en = "session"}, empty = {en = "empty"}, full = {en = "full"}}}}}
self = {}
function self:read_save(slot) return storage[slot] end
local function dense(value)
    if type(value) ~= "table" then assert(type(value) == "string" or type(value) == "number") return end
    local count = 0
    for k, v in pairs(value) do
        assert(type(k) == "number" and k >= 1 and k <= #value and k % 1 == 0, "Expected dense Lua array")
        dense(v)
        count = count + 1
    end
    assert(count == #value)
end
function self:try_write_save(slot, value)
    dense(value)
    if writable then storage[slot] = value end
    return writable
end
function self:ui_set_value(id, value) fields[id] = value end
function self:ui_value(id) return fields[id] end
function self:ui_text(id, value) text[id] = value end
function self:ui_class(id, name, active) classes[id .. name] = active end
function self:ui_visible() end
function self:local_datetime() return today end
function self:pressed() return false end
dofile("assets_public/importers/unity/runtime/unity_panels.lua")

local function menu(kind)
    local m = {id = kind, panel = {kind = kind, field = kind, slot = kind, limit = 2, daily = true}}
    panelOpen(m)
    return m
end

local memo = menu("memo")
fields.memo = "周末计划\n<a>&"
panelItem(memo, {op = "save"})
assert(text["memo-status"] == "saved")
fields.memo = ""
memo = menu("memo")
assert(fields.memo == "周末计划\n<a>&")
writable = false
fields.memo = "pending"
panelItem(memo, {op = "save"})
assert(fields.memo == "pending" and text["memo-status"] == "session")
writable = true
storage.memo = {2, "unknown"}
menu("memo")
assert(fields.memo == "pending")

local list = menu("list")
fields.list = "   "
panelItem(list, {op = "append"})
assert(text["list-status"] == "empty")
fields.list = " 散步 "
panelItem(list, {op = "append"})
panelItem(list, {op = "mark", value = 1})
assert(storage.list[2][1][2] == "20280228")
list = menu("list")
assert(text["list-row-1"] == "[x] 散步")
today = "20280229102005"
panelStep(function() return false end, nil, list)
assert(text["list-row-1"] == "[ ] 散步")
panelItem(list, {op = "mark", value = 1})
panelItem(list, {op = "clear"})
assert(#storage.list[2] == 0)
local calendar = menu("month")
assert(text["month-day-31"] == "29" and classes["month-day-31today"])
panelItem(calendar, {op = "month", value = 1})
assert(text["month-month"] == "2028 / 03" and not classes["month-day-31today"])
local close = 0
for _, expected in ipairs({true, false}) do
    panelStep(function(id) return id == "eye" end, function() close = close + 1 end, calendar)
    assert(classes["mainhud-concealed"] == expected and classes.eyerestore == expected)
end
assert(close == 2)

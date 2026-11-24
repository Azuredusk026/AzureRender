local action, saved, denied, locale = nil, nil, false, 3
local values, shown, texts = {}, {}, {}
local host = {
    pressed = function(_, key) return key == action end,
    read_save = function() return saved end,
    try_write_save = function(_, _, value) if denied then return false end; saved = value; return true end,
    ui_value = function(_, id) return values[id] or "" end,
    ui_set_value = function(_, id, value) values[id] = value end,
    ui_visible = function(_, id, value) shown[id] = value end,
    ui_text = function(_, id, value) texts[id] = value end,
}
local words = {title="Title", body="Date", confirm="{0}/{1}", warning="Once", confirmed="Confirmed",
               ok="OK", cancel="Cancel", month="Month", day="Day", error="Error"}
local function translate(value) return type(value) == "table" and value[locale] or value end
local profile = new_room_birthday(host, words, translate)
local function tap(name)
    action = "birthday-" .. name
    profile:update(false)
    action = nil
end
tap("open")
assert(shown["birthday-entry"] and not shown["birthday-submit"])
values["birthday-first"], values["birthday-second"] = "2", "31"
tap("review")
assert(shown["birthday-warning"] and not shown["birthday-submit"] and texts["birthday-message"] == "2/29")
tap("submit")
assert(saved == nil)
tap("cancel")
assert(shown["birthday-entry"])
locale=7
profile:update(true)
assert(values["birthday-first"] == "29" and values["birthday-second"] == "2")
tap("review")
tap("ack")
denied = true
tap("submit")
assert(saved == nil and texts["birthday-message"] == "Error")
denied = false
tap("submit")
assert(saved[1] == 1 and saved[2] == 2 and saved[3] == 29)
saved = {1.0, 2.0, 29.0}
profile = new_room_birthday(host, words, translate)
assert(not shown["birthday-open"] and shown["birthday-date"] and texts["birthday-date"] == "29/2")
saved = {2, "future"}
profile = new_room_birthday(host, words, translate)
tap("open")
tap("submit")
assert(saved[1] == 2 and not shown["birthday-entry"])

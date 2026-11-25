local action, failure, saved
local fields, labels, visible = {}, {}, {}
local locale = 3
self = {
    pressed = function(_, key) return key == action end,
    read_save = function(_, slot)
        if slot == "room-language" then return {1, locale} end
        assert(slot == "notes")
        return saved
    end,
    try_write_save = function(_, slot, value)
        assert(slot == "notes")
        if failure then return false end
        saved = value
        return true
    end,
    ui_visible = function(_, id, flag) visible[id] = flag end,
    ui_text = function(_, id, value) labels[id] = value end,
    ui_value = function(_, id) return fields[id] or "" end,
    ui_set_value = function(_, id, value) fields[id] = value end,
}

local function press(name)
    action = name
    update(1 / 60)
    action = nil
end

init()
press("notes-toggle")
assert(labels["notebook-title"] == "笔记")
assert(fields["note-title"] == "新页面", "Initial page needs the current room locale")
assert(visible["notebook-row-1"] and not visible["notebook-row-2"])
fields["note-title"] = "<第一页>"
press("notes-save")
assert(labels["notebook-row-1-label"] == "<第一页>")
for i = 2, 11 do
    press("notes-new")
    fields["note-title"] = "Page " .. i
    press("notes-save")
end
assert(labels["notebook-row-1-label"] == "Page 11")
assert(not visible["notebook-row-2"])
press("notes-prev")
assert(labels["notebook-row-1-label"] == "<第一页>")
assert(visible["notebook-row-10-active"])
fields["note-text"] = "未保存"
failure = true
press("notebook-select-2")
assert(visible["notebook-row-10-active"] and fields["note-text"] == "未保存")
press("notes-toggle")
assert(visible["notes-panel"])
failure = false
press("notebook-select-2")
assert(visible["notebook-row-2-active"] and fields["note-title"] == "Page 2")
assert(saved[3][10][3] == "未保存")
press("notes-toggle")
locale = 2
press("notes-toggle")
assert(labels["notebook-title"] == "Notes")
assert(fields["note-title"] == "Page 2")

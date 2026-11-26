local properties = {mode = 0, resolution = 0, alwaysOnTop = false, locale = 3, vsync = false}
local node = {
    get = function(_, component, key) assert(component == "azure.window-presentation"); return properties[key] end,
    set = function(_, component, key, value) assert(component == "azure.window-presentation"); properties[key] = value end,
}
local action, reject, writes = nil, false, 0
local saved, visible, labels, fields = {}, {}, {}, {}
self = {
    find = function(_, name) assert(name == "room-display-window"); return node end,
    pressed = function(_, name) return action == name end,
    read_save = function(_, name) return saved[name] end,
    try_write_save = function(_, name, value)
        if reject then return false end
        saved[name], writes = value, writes + 1
        return true
    end,
    ui_visible = function(_, name, value) visible[name] = value end,
    ui_text = function(_, name, value) labels[name] = value end,
    ui_set_value = function(_, name, value) fields[name] = value end,
    ui_value = function(_, name) return fields[name] end,
}
local function press(name)
    action = name
    update()
    action = nil
end
init()
press("display-toggle")
assert(visible["settings-general"] and not visible["settings-graphics"] and visible["settings-in-use"])
press("settings-tab-graphics")
assert(labels["settings-title"] == "设置" and visible["settings-graphics-active"])
press("settings-mode-windowed")
press("settings-vsync-off")
assert(writes == 0)
press("settings-resolution-menu")
press("settings-resolution-2")
assert(properties.resolution == 2 and not visible["settings-resolution-menu"] and saved["room-window-settings"][3] == 2)
press("settings-mode-full")
assert(properties.mode == 1 and not visible["display-resolution-row"] and visible["settings-mode-full-mark"])
press("settings-resolution-menu")
assert(not visible["settings-resolution-menu"])
reject = true
press("settings-mode-windowed")
press("settings-vsync-on")
assert(properties.mode == 1 and not properties.vsync and labels["display-status"] ~= "")
reject = false
press("settings-mode-windowed")
press("settings-vsync-on")
assert(properties.mode == 0 and properties.vsync and visible["display-resolution-row"])
for locale = 1, 7 do
    properties.locale = locale
    update()
    assert(labels["settings-title"] ~= "" and labels["settings-resolution-3"] ~= "")
end
press("display-toggle")
assert(not visible["display-panel"] and not visible["settings-in-use"])

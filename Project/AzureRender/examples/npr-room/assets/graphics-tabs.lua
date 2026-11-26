local graphicsTab = false
local resolutionMenu = false

local function showResolutionMenu(visible)
    resolutionMenu = visible
    self:ui_visible("settings-resolution-menu", visible)
end

local function resolutionChoice()
    for index = 0, 3 do
        if self:pressed("settings-resolution-" .. index) then return index end
    end
end

local function changeMode(value)
    return self:pressed("display-mode")
        or value == 0 and self:pressed("settings-mode-full")
        or value == 1 and self:pressed("settings-mode-windowed")
end

local function changeVsync(value)
    return self:pressed("display-vsync")
        or value and self:pressed("settings-vsync-off")
        or not value and self:pressed("settings-vsync-on")
end

local function drawTabLabels(locale)
    local index = tabNames.settings[locale] and locale or 2
    for id, key in pairs(settingsTextKeys) do
        self:ui_text(id, tabNames[key][index])
    end
end

local function showSettingsTab(graphics)
    showResolutionMenu(false)
    graphicsTab = graphics
    self:ui_visible("settings-graphics", graphics)
    self:ui_visible("settings-general", not graphics)
    self:ui_visible("settings-general-active", not graphics)
    self:ui_visible("settings-graphics-active", graphics)
end

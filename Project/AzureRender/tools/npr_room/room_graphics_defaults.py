"""Restore the supplied desktop graphics defaults through the existing project save slots."""

from copy import deepcopy

from .room_graphics_panel import CHOICE
from .room_parity_audit import require
from .room_ui_project import replace_once


DEFAULTS = "settings-graphics-defaults"
RATES = "settings-rates-reset"
STYLE = """
#display-panel #settings-rates-reset, #display-panel #settings-graphics-defaults {
    display: inline-block; width: 32vh; height: 2.85vh; padding: .37vh .55vh;
    font-size: 1.85vh; margin: .7vh 0 0 3.2vh;
}
#display-panel #settings-graphics-defaults { margin-left: 2.1vh; }
#display-panel #settings-graphics-defaults.unavailable {
    background-color: #201f33; color: #a3a0be; pointer-events: none;
}
"""

RESET = """
local desktopReset = "settings-graphics-defaults"
local desktopCaptions = {
    "初期設定 1080p・高", "Defaults · 1080p High", "初始设置 · 1080p 高", "初始設定 · 1080p 高",
    "Padrão · 1080p Alta", "초기화 · 1080p 높음", "Сброс · 1080p Выс."
}
local desktopFailed = {
    "一部の設定を保存できません", "Some settings could not be saved.", "部分设置未保存，请检查后重试。",
    "部分設定未儲存，請檢查後重試。", "Alguns ajustes não foram salvos.", "일부 설정을 저장하지 못했습니다.",
    "Часть настроек не сохранена."
}
local desktopSaved = {
    "保存しました。画質は再起動後に反映", "Saved. Quality applies on restart.", "已保存，画质档位在重启后生效。",
    "已儲存，畫質在重新啟動後生效。", "Salvo. Reinicie para aplicar a qualidade.",
    "저장되었습니다. 화질은 재시작 후 적용됩니다.", "Сохранено. Качество после перезапуска."
}
local resetLocale, resetAvailable

local function desktopChanged(value)
    return value[2] ~= 0 or value[3] ~= 2 or window:get(component, "vsync") == true
        or frameRates[1] ~= 60 or frameRates[2] ~= 24 or quality ~= 2 or percent ~= 100
end

local function showDesktopReset(value)
    if not open or not graphicsTab then return end
    local locale = window:get(component, "locale")
    if not desktopCaptions[locale] then locale = 2 end
    if resetLocale ~= locale then
        resetLocale = locale
        self:ui_text(desktopReset, desktopCaptions[locale])
    end
    local active = desktopChanged(value) and not window:get(component, "pending")
    if resetAvailable ~= active then
        resetAvailable = active
        self:ui_class(desktopReset, "unavailable", not active)
    end
end

local function compatibleDesktopSave(key, count)
    local previous = self:read_save(key)
    if previous == nil then return true end
    if type(previous) ~= "table" or #previous ~= count or previous[1] ~= 1 then return false end
    if key == slot then
        return validOption(previous[2], 0, 1) and validOption(previous[3], 0, 3)
            and type(previous[4]) == "boolean"
    elseif key == graphicsSlot then
        return validOption(previous[2], 0, 2) and validOption(previous[3], 35, 100)
    elseif key == frameRateSlot then
        return validFrameRate(previous[2]) and validFrameRate(previous[3])
    end
    return key == vsyncSlot and type(previous[2]) == "boolean"
end

local function restoreDesktop(value)
    if not compatibleDesktopSave(slot, 4) or not compatibleDesktopSave(graphicsSlot, 3)
        or not compatibleDesktopSave(frameRateSlot, 3) or not compatibleDesktopSave(vsyncSlot, 2) then
        return false
    end
    -- Each setting group has its own durable record. Never apply a refused group.
    if frameRates[1] ~= 60 or frameRates[2] ~= 24 then
        if not persist(frameRateSlot, {1, 60, 24}) then return false end
        frameRates = {60, 24}
        applyFrameRates()
    end
    if window:get(component, "vsync") == true then
        if not persist(vsyncSlot, {1, false}) then return false end
        window:set(component, "vsync", false)
    end
    if quality ~= 2 or percent ~= 100 then
        if not persist(graphicsSlot, {1, 2, 100}) then return false end
        quality, percent = 2, 100
        publishSavedScale()
    end
    if value[2] ~= 0 or value[3] ~= 2 then
        local target = {1, 0, 2, value[4]}
        if not store(target) then return false end
        apply(target)
    end
    return true
end

local function editDesktopReset(value)
    if not open or not graphicsTab or not self:pressed(desktopReset) then return false end
    showQualityMenu(false)
    showResolutionMenu(false)
    if not window:get(component, "pending") and desktopChanged(value) then
        local messages = restoreDesktop(value) and desktopSaved or desktopFailed
        self:ui_text("display-status", messages[resetLocale] or messages[2])
    end
    showOptions(true)
    showFrameRates()
    value = current()
    show(value)
    showDesktopReset(value)
    return true
end
"""


def verify_defaults(project, document, controller):
    require(isinstance(project, dict) and isinstance(project.get("runtime"), dict)
            and isinstance(project["runtime"].get("input"), dict)
            and project["runtime"]["input"].get(DEFAULTS) == []
            and isinstance(document, str) and document.count(f'data-action="{DEFAULTS}"') == 1
            and isinstance(controller, str) and controller.count(f'local desktopReset = "{DEFAULTS}"') == 1
            and controller.count("if editDesktopReset(value) then return end") == 1,
            "Missing desktop reset action")


def graphics_defaults(project, document, controller):
    """Attach after the desktop layout. Keep the standalone frame-rate reset available."""
    require(isinstance(project, dict) and isinstance(project.get("runtime"), dict)
            and isinstance(document, str) and isinstance(controller, str), "Missing desktop layout")
    inputs = project["runtime"].get("input")
    require(isinstance(inputs, dict) and inputs.get(CHOICE) == [] and inputs.get(RATES) == []
            and DEFAULTS not in inputs and DEFAULTS not in document and DEFAULTS not in controller,
            "Unexpected desktop actions")
    for key in ("room-window-settings", "room-vsync", "room-frame-rates", "room-graphics-options"):
        require(controller.count(f'"{key}"') == 1, "Missing save slot")
    button = f'<button id="{RATES}" data-action="{RATES}"></button>'
    action = f'<button id="{DEFAULTS}" data-action="{DEFAULTS}"></button>'
    page = replace_once(document, button, button + action)
    page = replace_once(page, "</head>", "<style>" + STYLE + "</style>\n</head>")
    script = replace_once(controller, "    show(value)\nend", "    show(value)\n    showDesktopReset(value)\nend")
    script = replace_once(script, "local resetPanel", RESET + "\nlocal resetPanel")
    marker = "    displayedLocale, menuCaption = nil, nil"
    script = replace_once(script, marker, marker + "\n    resetLocale, resetAvailable = nil, nil")
    marker = "    if saved and not same(value, saved)"
    script = replace_once(script, marker, "    if editDesktopReset(value) then return end\n" + marker)
    output = deepcopy(project)
    output["runtime"]["input"][DEFAULTS] = []
    verify_defaults(output, page, script)
    return output, page, script

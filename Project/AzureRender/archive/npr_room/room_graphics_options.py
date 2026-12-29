"""In-memory Room graphics preferences. No installation or renderer side effects."""

from copy import deepcopy
import json

from .room_ui_project import replace_once


QUALITY = ("low", "medium", "high")
DESKTOP_TIER = 2
QUALITY_ACTIONS = tuple("settings-quality-" + name for name in QUALITY)
COMMIT = "settings-scale-commit"
ACTIONS = (*QUALITY_ACTIONS, COMMIT)
SCALE_ID = "settings-scale-percent"
PREVIEW_STYLE = """
#display-panel #settings-quality-row button { width: 10vh; }
#display-panel #settings-scale-percent {
    width: 30vh; height: 2.4vh; padding: .4vh .6vh; background-color: #373550;
}
#settings-scale-percent slidertrack { height: 2.4vh; background-color: #57537a; }
#settings-scale-percent sliderbar { width: 2.4vh; height: 2.4vh; background-color: #76dddf; }
#settings-scale-value { width: 8vh; margin-left: 1vh; }
"""
LABELS = {
    "quality": ("描画品質", "Render quality", "渲染质量", "渲染品質", "Qualidade", "렌더링 품질", "Качество"),
    "low": ("低", "Low", "低", "低", "Baixa", "낮음", "Низкое"),
    "medium": ("中", "Medium", "中", "中", "Média", "중간", "Среднее"),
    "high": ("高", "High", "高", "高", "Alta", "높음", "Высокое"),
    "scale": ("解像度スケール", "Resolution scale", "分辨率缩放", "解析度縮放", "Escala", "해상도 배율", "Масштаб"),
}


def markup():
    buttons = "".join(f'<button id="{name}" data-action="{name}"></button>' for name in QUALITY_ACTIONS)
    return f"""<div class="settings-row" id="settings-quality-row"><span class="settings-row-label" id="settings-quality-label"></span>{buttons}</div>
<div class="settings-row"><span class="settings-row-label" id="settings-scale-label"></span>
<input id="{SCALE_ID}" type="range" min="35" max="100" step="1" value="100"
       data-action="{COMMIT}" data-action-on-blur="{COMMIT}"/>
<span id="settings-scale-value"></span></div>
"""


# The preferences share the project's checked save path. Vsync stays with the
# window controller. A request records intent only, never an applied GPU state.
CONTROLLER = """
local graphicsSlot = "room-graphics-options"
local qualityNames = {"low", "medium", "high"}
local labels = @labels@
local quality, percent, preview, optionsLocale

local function validOption(number, minimum, maximum)
    return type(number) == "number" and number >= minimum and number <= maximum and number % 1 == 0
end

local function showOptions(reset)
    local locale = window:get(component, "locale")
    if not labels.quality[locale] then locale = 2 end
    if locale ~= optionsLocale then
        self:ui_text("settings-quality-label", labels.quality[locale])
        self:ui_text("settings-scale-label", labels.scale[locale])
        for _, name in ipairs(qualityNames) do
            self:ui_text("settings-quality-" .. name, labels[name][locale])
        end
        optionsLocale = locale
    end
    for index, name in ipairs(qualityNames) do
        self:ui_class("settings-quality-" .. name, "selected", index == quality + 1)
    end
    if reset then
        preview = percent
        self:ui_set_value("settings-scale-percent", tostring(percent))
    end
    self:ui_text("settings-scale-value", tostring(preview) .. "%")
end

local function loadOptions()
    local data = self:read_save(graphicsSlot)
    quality, percent, optionsLocale = @initial@, 100, nil
    if type(data) == "table" and #data == 3 and data[1] == 1
        and validOption(data[2], 0, 2) and validOption(data[3], 35, 100) then
        quality, percent = math.floor(data[2]), math.floor(data[3])
    end
    showOptions(true)
end

local function editOptions()
    local selected = quality
    local commit = self:pressed("settings-scale-commit") or self:pressed("settings-tab-general")
        or self:pressed("display-toggle")
    for index, name in ipairs(qualityNames) do
        if self:pressed("settings-quality-" .. name) then
            selected, commit = index - 1, true
        end
    end
    local raw = self:ui_value("settings-scale-percent")
    local scale = type(raw) == "string" and raw:match("^%d+%.?%d*$") and tonumber(raw)
    if not validOption(scale, 35, 100) then
        showOptions(true)
        return
    end
    scale = math.floor(scale)
    if commit and (selected ~= quality or scale ~= percent) then
        if persist(graphicsSlot, {1, selected, scale}) then
            quality, percent = selected, scale
        end
        showOptions(true)
    elseif preview ~= scale or optionsLocale ~= window:get(component, "locale") then
        preview = scale
        showOptions(false)
    end
end

local function graphicsRequest()
    return {
        quality = qualityNames[quality + 1],
        ["render.scalePercent"] = percent,
        vsync = window:get(component, "vsync") == true
    }
end
"""


def checked_initial_tier(value):
    if type(value) is not int or value not in range(len(QUALITY)):
        raise ValueError("Invalid initial quality")
    return value


def assemble_preview(project, document, controller, *, initial_tier=DESKTOP_TIER):
    """Return detached inputs for tests. Keep the production bundle unchanged."""
    initial_tier = checked_initial_tier(initial_tier)
    candidate = deepcopy(project)
    actions = candidate["runtime"]["input"]
    if any(name in actions for name in ACTIONS) or any(
            f'id="{name}"' in document for name in (*ACTIONS, SCALE_ID)):
        raise ValueError("Graphics option already present")
    actions.update({name: [] for name in ACTIONS})
    row = '<div class="settings-row"><span class="settings-row-label" id="display-vsync-label">'
    document = replace_once(document, row, markup() + row)
    document = replace_once(document, "</head>", "<style>" + PREVIEW_STYLE + "</style>\n</head>")
    labels = ",\n".join(key + "={" + ",".join(json.dumps(s, ensure_ascii=False) for s in values) + "}"
                        for key, values in LABELS.items())
    options = CONTROLLER.replace("@labels@", "{\n" + labels + "\n}")
    options = replace_once(options, "@initial@", str(initial_tier))
    controller = replace_once(controller, "function init()", options + "\nfunction init()")
    controller = replace_once(controller, "    loadFrameRates()", "    loadFrameRates()\n    loadOptions()")
    marker = "    if open then editFrameRates() end"
    controller = replace_once(controller, marker, marker + "\n    if open and graphicsTab then editOptions() end")
    return candidate, document, controller

"""Localize the mounted Room utility controls using its existing language selector."""
import json
import re

from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_ui_project import replace_once


LABELS = {
    "views-nature": ("Nature", "自然与季节", "自然與季節"),
    "views-weather": ("Weather", "时间与天气", "時間與天氣"),
    "views-stories": ("Scenes", "故事与旅行", "故事與旅行"),
    "views-extras": ("Collection", "收藏", "收藏"),
    "settings-presets-title": ("Frame limit", "帧率预设", "影格率預設"),
    "settings-rates-reset": ("Defaults", "恢复默认帧率", "還原預設影格率"),
    "ambient-page-prev": ("Previous page", "上一页", "上一頁"),
    "ambient-page-next": ("Next page", "下一页", "下一頁"),
    "ambient-purchase-confirm": ("Buy", "购买", "購買"),
    "ambient-purchase-cancel": ("Cancel", "取消", "取消"),
    "notes-heading": ("Notebook", "笔记", "筆記"),
    "todo-heading": ("Tasks", "待办事项", "待辦事項"),
    "note-prev": ("Previous", "上一页", "上一頁"),
    "note-next": ("Next", "下一页", "下一頁"),
    "note-new": ("New page", "新建笔记", "新增筆記"),
    "note-save": ("Save", "保存", "儲存"),
    "note-up": ("Move up", "上移", "上移"),
    "note-down": ("Move down", "下移", "下移"),
    "note-delete": ("Delete", "删除", "刪除"),
    "todo-list-label": ("List", "清单", "清單"),
    "todo-progress-label": ("Completed", "已完成", "已完成"),
    "todo-task-label": ("Task", "任务", "任務"),
    "todo-list-prev": ("Previous list", "上一清单", "上一清單"),
    "todo-list-next": ("Next list", "下一清单", "下一清單"),
    "todo-list-new": ("New list", "新建清单", "新增清單"),
    "todo-list-delete": ("Delete list", "删除清单", "刪除清單"),
    "todo-task-new": ("Add task", "添加任务", "新增任務"),
    "todo-save": ("Save", "保存", "儲存"),
    "todo-task-prev": ("Previous", "上一项", "上一項"),
    "todo-task-next": ("Next", "下一项", "下一項"),
    "todo-task-up": ("Up", "上移", "上移"),
    "todo-task-down": ("Down", "下移", "下移"),
    "todo-task-delete": ("Delete", "删除", "刪除"),
    "work-today-label": ("Today", "今日", "今日"),
    "work-total-label": ("Total", "累计", "累計"),
}


def window_sections(document, groups):
    marker = '<div id="room-window-options-list">'
    before, remainder = document.split(marker)
    buttons, end = remainder.split("</div>", 1)
    items = {}
    for item in buttons.strip().splitlines():
        match = re.fullmatch(r'<button id="room-select-window-reference-window-(\d+)" [^>]*>[^<]*</button>', item)
        if not match or int(match[1]) in items:
            raise ValueError("Invalid window menu item")
        items[int(match[1])] = item
    if sorted(items) != sorted(index for group in groups.values() for index in group):
        raise ValueError("Window catalogue does not match the menu")
    sections = []
    for key, indices in groups.items():
        if f"views-{key}" not in LABELS:
            raise ValueError(f"Missing window section label {key}")
        sections.append(f'<span class="window-section" id="views-{key}"></span>')
        sections.extend(items[index] for index in indices)
    return before + marker + "\n".join(sections) + "</div>" + end


def utility_markup(document):
    document = replace_once(document, 'id="timer-end-button" data-action="timer-reset"',
                            'id="timer-end-button" data-action="timer-stopwatch"')
    document = window_sections(document, json.loads((ASSETS / "room-window-sections.json").read_bytes()))

    marker = '<div id="display-status"></div>'
    rates = "".join(f'<button id="settings-rate-{rate}" data-action="settings-rate-{rate}">{rate}</button>'
                    for rate in FRAME_RATES)
    presets = ('<div class="settings-row"><span class="settings-row-label" id="settings-presets-title"></span>'
               + rates + '</div><button id="settings-rates-reset" data-action="settings-rates-reset"></button>')
    document = replace_once(document, "</div>\n" + marker, presets + "\n</div>\n" + marker)
    # The calendar lives on the side rail, outside the timer control group.
    document = replace_once(document, "#timer-controls #timer-stats { decorator:",
                            "#opening-room-facilities #timer-stats { decorator:")
    document = replace_once(document, "#timer-controls #timer-stats:hover, #timer-controls #timer-stats:focus",
                            "#opening-room-facilities #timer-stats:hover, #opening-room-facilities #timer-stats:focus")
    for placeholder in ("List title", "Task name"):
        document = replace_once(document, f' placeholder="{placeholder}"', "")
    document = replace_once(document, 'placeholder="Due date YYYY-MM-DD"', 'placeholder="YYYY-MM-DD"')
    for panel in ("notes", "todo"):
        marker = f'<div id="{panel}-panel" style="display: none;">'
        heading = f'<span class="utility-title" id="{panel}-heading"></span>'
        document = replace_once(document, marker, marker + heading)
    for key in ("list", "task", "progress"):
        identity = f"todo-{key}-label"
        original = LABELS[identity][0]
        document = replace_once(document, f'<span class="todo-caption">{original} ',
                                f'<span class="todo-caption"><span id="{identity}"></span> ')
    for key in ("today", "total"):
        identity = f"work-{key}-label"
        original = LABELS[identity][0]
        document = replace_once(document, f'{original} <span id="work-{key}">',
                                f'<span id="{identity}"></span> <span id="work-{key}">')
    styles = (ASSETS / "room-utility-panels.rcss").read_text(encoding="utf-8")
    head, body = document.rsplit("</style>", 1)
    return head + styles + "\n</style>" + body


def utility_labels(program):
    program = program.replace('self:pressed("timer-reset")',
                              '(self:pressed("timer-reset") or self:pressed("timer-stopwatch"))')
    marker = 'string.format(" · Level %d · Points %d", growth[1], growth[3])'
    program = replace_once(program, marker, '''string.format(roomLanguage:text({
                    " · レベル %d · ポイント %d", " · Level %d · Points %d", " · 等级 %d · 积分 %d",
                    " · 等級 %d · 積分 %d", " · Nível %d · Pontos %d", " · 레벨 %d · 포인트 %d",
                    " · Уровень %d · Очки %d"}), growth[1], growth[3])''')
    marker = '    if phase == "idle" and self:pressed("timer-mode") then'
    program = replace_once(program, marker, '''    if phase == "idle" and (self:pressed("timer-mode")
        or (not countupMode and self:pressed("timer-stopwatch"))) then''')
    marker = '        self:ui_text("timer-phase", label)'
    program = replace_once(program, marker, marker + '''
        self:ui_class("timer-controls", "elapsed", countupMode)
        self:ui_class("timer-controls", "timing", phase ~= "idle")''')
    program = replace_once(program, '        self:ui_text("timer-value", time)',
                           '        self:ui_class("timer-value", "elapsed", countupMode)\n'
                           '        self:ui_text("timer-value", time)')
    marker = "    function dashboard:localize()"
    rows = []
    for identity, (fallback, simplified, traditional) in LABELS.items():
        values = [fallback, fallback, simplified, traditional, fallback, fallback, fallback]
        encoded = ", ".join(json.dumps(value, ensure_ascii=False) for value in values)
        rows.append(f'    labels["{identity}"] = {{{encoded}}}')
    result = replace_once(program, marker, "\n".join(rows) + "\n" + marker)
    if len(result.encode("utf-8")) > 1024 ** 2:
        raise ValueError("Room timer exceeds the script size limit")
    return result


def localize_script(program, labels):
    """The mounted controllers have isolated Lua environments and share the language slot."""
    for fallback, simplified, traditional in labels:
        key = json.dumps(fallback)
        if key not in program:
            raise ValueError(f"Missing label {fallback}")
        program = program.replace(key, f'roomText({key}, "{simplified}", "{traditional}")')
    return '''local function roomText(fallback, simplified, traditional)
    local saved = self:read_save("room-language")
    local index = type(saved) == "table" and saved[1] == 1 and saved[2] or 3
    if index == 3 then return simplified end
    if index == 4 then return traditional end
    return fallback
end

''' + program


def note_labels(program):
    return localize_script(program, [
        ("New Page", "新笔记", "新筆記"),
        ("This notebook requires a newer version.", "请升级后再打开此笔记。", "請升級後再開啟此筆記。"),
        ("Could not save this note.", "笔记保存失败。", "筆記儲存失敗。"),
    ])


def task_labels(program):
    return localize_script(program, [
        ("Complete", "完成", "完成"),
        ("Reopen", "重新打开", "重新開啟"),
        ("Working", "进行中", "進行中"),
        ("Completed", "已完成", "已完成"),
        ("This task list requires a newer version.", "请升级后再打开此清单。", "請升級後再開啟此清單。"),
        ("Could not save the task list.", "清单保存失败。", "清單儲存失敗。"),
        ("Enter a valid date as YYYY-MM-DD.", "请按 YYYY-MM-DD 输入有效日期。", "請按 YYYY-MM-DD 輸入有效日期。"),
    ])


def window_labels(program):
    labels = (ASSETS / "room-window-labels.lua").read_text(encoding="utf-8")
    marker = '        self:ui_visible("ambient-panel", open)'
    program = replace_once(program, marker, marker + '''
        self:ui_class("room-voice-caption", "over-menu", open)
        self:ui_class("timer-voice-caption", "over-menu", open)''')
    marker = "    if current ~= menu_selection then"
    program = replace_once(program, marker, marker + '''
        for action, id in pairs(scenery_actions) do
            self:ui_class(action, "selected", current == id)
        end''')
    marker = "    normal_ambient_update(dt)\n"
    program = replace_once(program, marker, "")
    marker = "    if index ~= window_menu_language then"
    program = replace_once(program, marker, '''    roomLocale = index
    normal_ambient_update(dt)
''' + marker + '''
        menu_selection = nil''')
    for source, replacement in (
        ('sounds[selected][4] or "Locked"', 'sceneName(sounds[selected][4]) or sceneName("Locked")'),
        ('sound[4] or "Locked"', 'sceneName(sound[4]) or sceneName("Locked")'),
        ('row.muted and "Enable" or "Mute"', 'sceneName(row.muted and "Enable" or "Mute")'),
        ('"Points: %d", wallet:balance()', '"%s · %d", sceneName("Points"), wallet:balance()'),
        ('name .. " · " .. price .. " points"', 'sceneName(name) .. " · " .. price .. " " .. sceneName("Points")'),
        ('affordable and "" or "Not enough points"', 'affordable and "" or sceneName("Not enough points")'),
        ('"ambient-status", hint or ""', '"ambient-status", accessHint(hint, environment_access[sounds[selected][1]]) or ""'),
        ('local name = source_window_rules[id][4]', '''local name = sceneName(source_window_rules[id][4])
            hint = accessHint(hint, source_window_rules[id])
            self:ui_class(action, "locked", status ~= "open")'''),
        ('case and ("Window view " .. case) or "Window view"',
         'case and sceneName(source_window_rules[current][4]) or sceneName("Window view")'),
    ):
        program = replace_once(program, source, replacement)
    return labels + "\n" + program


FRAME_RATES = (30, 60, 120, 144)


def display_labels(program):
    program = replace_once(program, "local graphicsTab = false", "local graphicsTab = true")
    marker = '    self:ui_text("display-status", "")'
    program = replace_once(program, marker, '''    self:ui_text("display-status", displayedLocale == 3 and "设置已保存"
        or displayedLocale == 4 and "設定已儲存" or "Saved")''')
    marker = '    self:ui_visible("settings-graphics", graphics)'
    program = replace_once(program, marker, marker + '''
    self:ui_class("settings-tab-general", "selected", not graphics)
    self:ui_class("settings-tab-graphics", "selected", graphics)''')
    marker = "local function showFrameRates()"
    choices = ", ".join(str(rate) for rate in FRAME_RATES)
    program = replace_once(program, marker, "local rateOptions = {" + choices + "}\n" + marker + '''
    for _, rate in ipairs(rateOptions) do
        self:ui_class("settings-rate-" .. rate, "selected", frameRates[1] == rate)
    end''')
    marker = "local function editFrameRates()"
    program = replace_once(program, marker, marker + '''
    if graphicsTab then
        local nextRates
        if self:pressed("settings-rates-reset") then nextRates = frameRateDefaults end
        for _, rate in ipairs(rateOptions) do
            if self:pressed("settings-rate-" .. rate) then nextRates = {rate, frameRates[2]} end
        end
        if nextRates then
            if persist(frameRateSlot, {1, nextRates[1], nextRates[2]}) then
                frameRates = nextRates
                applyFrameRates()
            end
            showFrameRates()
            return
        end
    end''')
    marker = "                        frameRates = values\n                        applyFrameRates()"
    return replace_once(program, marker, marker + "\n                        showFrameRates()")

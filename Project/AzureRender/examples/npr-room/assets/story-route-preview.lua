-- Read the selected part of a private chapter without awarding chapter completion.
local chapter = room_story_chapters[1]
local reader, dialogue, options
local prefix = "opening-story-"
local lang = route_language

function init()
    dialogue = new_story_dialogue(self, route_caption_speeds, function() return lang end)
    local ui = self
    local driver = {}
    function driver:clear()
        dialogue:clear()
        options = nil
        ui:ui_visible(prefix .. "options", false)
    end
    function driver:begin()
        ui:ui_visible(prefix .. "start", false)
    end
    function driver:finish()
        self:clear()
        ui:ui_visible(prefix .. "start", true)
    end
    function driver:choices(rows)
        options = rows
        for i = 1, 4 do
            ui:ui_visible(prefix .. "option-" .. i, rows[i] ~= nil)
            if rows[i] then ui:ui_text(prefix .. "option-label-" .. i, rows[i].translations[lang]) end
        end
        ui:ui_visible(prefix .. "options", true)
    end
    function driver:text(row) dialogue:show(row) end
    function driver:textReady() return dialogue:ready() end
    function driver:reveal() dialogue:fastForward() end
    function driver:motion() end
    function driver:effect() end
    reader = new_room_story(driver, {canStart = function() return true end, complete = function() return true end})
    ui:ui_text(prefix .. "start", chapter.title[lang])
    ui:ui_visible(prefix .. "log", false)
    ui:ui_visible(prefix .. "start", true)
end

function update(dt)
    if reader:state() == "idle" then
        if self:pressed(prefix .. "start") then reader:start(chapter, chapter.unlockLevel, true, false) end
    end
    local input
    if options then
        for i = 1, #options do
            if self:pressed(prefix .. "option-" .. i) then input = i end
        end
    end
    if self:pressed(prefix .. "next") then input = "next" end
    dialogue:update(dt)
    reader:update(dt, input)
    self:ui_visible(prefix .. "next", reader:state() == "text")
end

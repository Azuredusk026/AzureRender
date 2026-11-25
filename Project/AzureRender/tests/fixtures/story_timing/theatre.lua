local story, actor
local chapter = {group = "print-workshop", commands = commands}

local function prepare()
    local host = self
    actor = assert(self:find("pencil"))
    local driver, progress = {}, {}
    function progress:canStart() return true end
    function progress:complete()
        return host:try_write_save("print-read", {1, chapter.group})
    end
    function driver:begin()
        actor:set("azure.animator", "state", "rest")
        host:ui_text("caption", "")
    end
    function driver:motion(row)
        if row.pose then actor:set("azure.animator", "state", row.pose) end
    end
    function driver:text(row)
        host:ui_text("caption", row.caption)
        if row.voice then host:audio_play() end
    end
    function driver:textReady() return true end
    function driver:clear() host:ui_text("caption", "") end
    function driver:finish()
        self:clear()
        actor:set("azure.animator", "state", "rest")
    end
    story = new_room_story(driver, progress)
end

function update(dt)
    if not story then prepare() end
    if self:pressed("enter") and story:state() == "idle" then story:start(chapter, 0, false, true) end
    local input
    if self:pressed("next") then input = "next" end
    if commands.signalAction and self:pressed(commands.signalAction) then input = "script" end
    story:update(dt, input)
end

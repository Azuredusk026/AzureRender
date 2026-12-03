local player
local language = function() return "en" end
local level = function() return 1 end

local chapter = {
    group = "harbor-lights", episode = 1, unlockLevel = 0,
    title = {en = "Harbor Lights"},
    commands = {
        {command = "Text", delay = 0, hold = 0.15,
            translations = {en = "The harbor is quiet tonight. Where shall we leave the lantern?"}},
        {command = "Selection", target = 4, translations = {en = "Climb to the lookout"}},
        {command = "Selection", target = 6, translations = {en = "Walk down to the pier"}},
        {command = "Text", delay = 0, hold = 0.15,
            translations = {en = "From the lookout, the lantern shines above the roofs."}},
        {command = "EndScenario"},
        {command = "Text", delay = 0, hold = 0.15,
            translations = {en = "At the pier, a small lamp marks the way home."}},
        {command = "EndScenario"},
    },
}

local presentation = {}

function presentation:begin()
    self.host:ui_visible("opening-story-panel", true)
    self.host:ui_visible("opening-story-status", false)
end

function presentation:finish(_, _, completed)
    self.host:ui_visible("opening-story-panel", false)
    self.host:ui_visible("opening-story-status", completed)
end

function presentation:motion() end
function presentation:update() end
function presentation:effect() end

function init()
    presentation.host = self
    local dialogue = new_story_dialogue(self, {en = 0.014}, language)
    player = new_story_player(self, {chapter}, dialogue, language, level, presentation, {})
end

function update(dt)
    player:update(dt, true, false)
end

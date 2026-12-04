local function new_joined_story_body(select)
    local body = new_story_body(select, story_body_states)
    local supported = false
    return {
        begin = function(_, chapter)
            supported = joinedBodyChapters[chapter.group] == true
            if supported then body:begin(chapter) end
        end,
        row = function(_, row)
            if supported then body:row(row) end
        end,
        effect = function(_, row)
            if supported then body:effect(row) end
        end,
        finish = function()
            if supported then body:finish() end
            supported = false
        end,
    }
end

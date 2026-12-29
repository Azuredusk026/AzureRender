
return function(history)
    self = {
        read_save = function(_, slot) return slot == "room-unlocks" and history or nil end,
        ui_text = function() end,
        ui_class = function() end,
        ui_visible = function() end,
    }
    assert(#tracks == 43 and tracks[35][3] == "Without You" and tracks[35][7] == "main_32")
    refreshAvailability()
    local ending = false
    for _, index in ipairs(available) do
        if tracks[index][7] == "main_32" then
            assert(tracks[index][3] == "Without You")
            ending = true
        end
    end
    return #available, ending
end

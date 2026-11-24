local access, window

local function redraw()
    local state = access:state(1)
    self:ui_visible("select", state == "open")
    self:ui_visible("locked", state == "locked")
    self:ui_visible("art", window:active())
    self:ui_text("active", window:active() and item.ItemType or "Clear sky")
end

function update()
    if not window then
        local host = self
        local clock = host:read_save("fixture-clock")
        local reader = {
            read_save = function(_, slot) return host:read_save(slot) end,
            local_datetime = function() return clock and clock[1] or host:local_datetime() end
        }
        access = access_for(reader)
        window = new_room_window(host, item.ItemType, item.ItemType,
            function() return access:state(1) == "open" end, function() return false end)
        redraw()
    end
    if self:pressed("select") and access:state(1) == "open" then
        window:set(not window:active())
        redraw()
    end
end

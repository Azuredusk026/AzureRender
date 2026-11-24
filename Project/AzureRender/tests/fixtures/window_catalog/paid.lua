local wallet, access, wheel, park
local offered = false

local function redraw()
    self:ui_text("balance", string.format("Points: %d", wallet:balance()))
    self:ui_text("wheel-state", wheel:active() and "Wheel on" or "Wheel off")
    self:ui_text("park-state", park:active() and "Park on" or "Park off")
    self:ui_visible("park-art", park:active())
    self:ui_visible("wheel-art", wheel:active())
    self:ui_visible("confirm", offered)
end

function update()
    if not wallet then
        wallet = new_room_wallet(self, {[item.ItemType] = {tonumber(item.Arg1), expires}})
        access = new_ambient_access(wallet)
        wheel = new_room_window(self, item.ItemType, item.ItemType,
            function() return access:state(1) == "open" end, function() return false end)
        park = new_room_window(self, "Park", "Park",
            function() return true end, function() return true end)
        redraw()
    end
    if self:pressed("wheel") then
        if access:state(1) == "open" then
            wheel:set(not wheel:active())
            self:ui_text("status", "Selected")
        else
            local price, affordable = wallet:offer(item.ItemType)
            offered = affordable
            self:ui_text("status", affordable and ("Price: " .. price) or "Not enough points")
        end
        redraw()
    elseif self:pressed("confirm") and offered then
        offered = false
        if wallet:purchase(item.ItemType) then
            access:refresh()
            wheel:set(true)
            self:audio_play()
            self:ui_text("status", "Purchased")
        end
        redraw()
    elseif self:pressed("park") then
        offered = false
        park:set(not park:active())
        self:ui_text("status", "Selected")
        redraw()
    end
end

local wallet, firstPoints, cups
local open, confirming, credited, retry = false, false, false, 0
local refreshSeconds = 0
local slot = "room-cup-layout"
local default = "MugCup_1"
local upgraded = "Cup_2A"
local catalog = {[upgraded] = {3000, ""}}

local function readSelection()
    local record = self:read_save(slot)
    if record == nil then return default end
    if type(record) == "table" and record[1] == 1 and cups[record[2]] then
        return record[2]
    end
end

local function showCup(name)
    for id, node in pairs(cups) do
        node:set("azure.renderable", "visible", id == name)
    end
end

local function equip(name)
    local selection = readSelection()
    if not selection or (name ~= default and not wallet:owns(name)) then return false end
    if selection ~= name and not self:try_write_save(slot, {1, name}) then return false end
    showCup(name)
    return true
end

local function refresh()
    refreshSeconds = 0.25
    wallet:refresh()
    self:ui_text("room-cup-balance", tostring(wallet:balance()) .. " points")
    self:ui_text("room-cup-offer", wallet:owns(upgraded) and "Equip studio cup" or "Studio cup")
    self:ui_visible("room-cup-purchase", confirming)
    local cost, affordable = wallet:offer(upgraded)
    if confirming then
        self:ui_text("room-cup-price", cost and tostring(cost) .. " points" or "Purchased")
        self:ui_visible("room-cup-confirm", affordable == true)
    end
end

function init()
    firstPoints = new_room_first_points(self, "20251225000000", 10000)
    wallet = new_room_wallet(self, catalog, function() return firstPoints:credit() end)
    cups = {
        [default] = assert(self:find("room-cup-default")),
        [upgraded] = assert(self:find("room-cup-purchased")),
    }
    local selection = readSelection()
    showCup(selection == upgraded and wallet:owns(upgraded) and upgraded or default)
    self:ui_visible("room-cup-shop-toggle", true)
    self:ui_visible("room-cup-shop", false)
end

function update(dt)
    if not credited then
        retry = retry - dt
        if retry <= 0 then
            credited = firstPoints:ensure()
            retry = 1
            if open then refresh() end
        end
    end

    if self:pressed("room-cup-shop-toggle") then
        open, confirming = not open, false
        self:ui_visible("room-cup-shop", open)
        self:ui_text("room-cup-status", "")
        if open then refresh() end
        return
    end
    if not open then return end

    if self:pressed("room-cup-confirm") and confirming then
        local bought, reason = wallet:purchase(upgraded)
        if bought then
            confirming = false
            local cue = self:find("room-purchase-cue")
            if cue then cue:try_audio_play() end
            self:ui_text("room-cup-status", equip(upgraded) and "Equipped" or "Purchased. Select the cup to retry equipping.")
        else
            self:ui_text("room-cup-status", reason == "insufficient" and "More points needed" or "Purchase could not be saved")
        end
    elseif self:pressed("room-cup-cancel") and confirming then
        confirming = false
        self:ui_text("room-cup-status", "")
    elseif self:pressed("room-cup-offer") then
        wallet:refresh()
        if wallet:owns(upgraded) then
            confirming = false
            self:ui_text("room-cup-status", equip(upgraded) and "Equipped" or "Cup selection could not be saved")
        else
            confirming = true
            self:ui_text("room-cup-status", "")
        end
    elseif self:pressed("room-cup-default-choice") then
        confirming = false
        self:ui_text("room-cup-status", equip(default) and "Equipped" or "Cup selection could not be saved")
    else
        refreshSeconds = refreshSeconds - dt
        if refreshSeconds <= 0 then refresh() end
        return
    end
    refresh()
end

local paid, basic = "Cup_2A", "MugCup_1"
local catalog = {[paid] = {3000, ""}}
local wallet, active, offering

local function display(skin)
    self:find(basic):set("azure.renderable", "visible", skin == basic)
    self:find(paid):set("azure.renderable", "visible", skin == paid)
    active = skin
    self:ui_text("active", skin)
end

local function balance()
    self:ui_text("balance", string.format("Points: %d", wallet:balance()))
end

local function closeOffer()
    offering = false
    self:ui_visible("confirm", false)
    self:ui_visible("unavailable", false)
end

local function equip(skin)
    if skin == active then return true end
    if not self:try_write_save("desk-cup", {1, skin}) then
        self:ui_text("status", "Could not save selection")
        return false
    end
    display(skin)
    return true
end

function update()
    if not wallet then
        wallet = new_room_wallet(self, catalog)
        local selection = self:read_save("desk-cup")
        local skin = basic
        if type(selection) == "table" and selection[1] == 1 and selection[2] == paid and wallet:owns(paid) then
            skin = paid
        end
        display(skin)
        balance()
        closeOffer()
        self:ui_visible("shop", false)
    end
    if self:pressed("desk") then
        wallet:refresh()
        balance()
        self:ui_visible("shop", true)
        self:ui_text("status", "Choose a cup")
        closeOffer()
    elseif self:pressed("paid") then
        closeOffer()
        if wallet:owns(paid) then
            if equip(paid) then self:ui_text("status", "Cup selected") end
        else
            local price, affordable = wallet:offer(paid)
            offering = affordable == true
            self:ui_text("status", affordable and ("Price: " .. price) or "Not enough points")
            self:ui_visible("confirm", offering)
            self:ui_visible("unavailable", not offering)
        end
    elseif offering and self:pressed("confirm") then
        closeOffer()
        local ok, reason = wallet:purchase(paid)
        balance()
        if ok then
            self:audio_play()
            if equip(paid) then self:ui_text("status", "Purchased and selected") end
        else
            self:ui_text("status", reason)
        end
    elseif self:pressed("basic") then
        closeOffer()
        if equip(basic) then self:ui_text("status", "Cup selected") end
    end
end

-- The sound grid and the view grid share the same ledger and confirmation area.
-- An offer never changes the selected view or starts a sound before confirmation.
local pendingWindow
local function marketText(en, hans, hant)
    return roomLocale == 3 and hans or roomLocale == 4 and hant or en
end

local function closeWindowOffer()
    if not pendingWindow then return end
    pendingWindow = nil
    displaySelection(true)
end

local function showWindowPrice()
    local name = source_window_rules[pendingWindow][4]
    local price, affordable = wallet:offer(name)
    if not price then closeWindowOffer(); return end
    self:ui_visible("ambient-purchase", true)
    self:ui_visible("ambient-purchase-confirm", affordable)
    self:ui_text("ambient-purchase-price", sceneName(name) .. " · " .. price .. " " .. sceneName("Points"))
    self:ui_text("ambient-purchase-balance", sceneName("Points") .. " · " .. wallet:balance())
    self:ui_text("ambient-status", affordable and "" or sceneName("Not enough points"))
end

local function chooseWindow(id)
    closeWindowOffer()
    if confirmPurchase then
        confirmPurchase = false
        displaySelection(true)
    end
    local rule = source_window_rules[id]
    local state, hint = access:state(id)
    if state == "open" then
        if not scenery_catalog:select(id) then
            self:ui_text("ambient-status", marketText("View not saved", "窗景保存失败", "窗景儲存失敗"))
        end
    elseif rule[1] == "purchase" and state == "locked" and window_list_open then
        pendingWindow = id
        showWindowPrice()
    else
        self:ui_text("ambient-status", accessHint(hint, rule) or "")
    end
end

local function updateWindowOffer()
    if not pendingWindow then return false end
    if self:pressed("ambient-purchase-cancel") then closeWindowOffer(); return true end
    if self:pressed("ambient-purchase-confirm") then
        local id = pendingWindow
        local name = source_window_rules[id][4]
        local purchased, reason = wallet:purchase(name)
        if not purchased and reason ~= "owned" then
            showWindowPrice()
            if reason == "save-failed" then
                self:ui_text("ambient-status", marketText("Purchase not saved", "购买保存失败", "購買儲存失敗"))
            end
            return true
        end
        if purchased then self:find("room-buy-item"):try_audio_play() end
        access:refresh()
        displayPage()
        closeWindowOffer()
        -- A failed view save keeps the purchase. A second selection retries
        -- only the view and never charges the player again.
        chooseWindow(id)
        return true
    end
    for _, action in ipairs({"ambient-toggle", "room-window-options-toggle", "room-window-options-close",
            "room-cycle-window-menu", "room-cycle-window-view", "ambient-mute", "ambient-quiet",
            "ambient-loud", "ambient-city-combined", "ambient-city-window", "ambient-store",
            "ambient-preset-1", "ambient-preset-2", "ambient-preset-3", "ambient-preset-4", "ambient-preset-5"}) do
        if self:pressed(action) then closeWindowOffer(); return false end
    end
    for _, sound in ipairs(sounds) do
        if self:pressed("ambient-select-" .. sound[1]) then closeWindowOffer(); return false end
    end
    if window_menu_language ~= roomLocale then showWindowPrice() end
    return false
end

function new_ferris_window(host, catalog, labels, defaultLanguage)
    local item = "FerrisWheel"
    local wallet = new_room_wallet(host, catalog)
    local window = new_room_window(host, item, "window-ferris-wheel", function() return wallet:owns(item) end,
        function() return wallet:bought(item) end)
    local offered = false
    local controller = {}
    function controller:update()
        local menu = host:pressed("ambient-toggle")
        local select = host:pressed("ferris-window")
        local confirm = host:pressed("ferris-buy")
        if not menu and not select and not confirm then return end
        wallet:refresh()
        local price, affordable = wallet:offer(item)
        if menu then offered = false
        elseif select and wallet:owns(item) then
            window:set(not window:active())
        elseif select then
            offered = affordable == true and not offered
        elseif confirm and offered then
            if wallet:purchase(item) then window:restore() end
            offered = false
        end
        local lang = host:read_save("room-language")
        local index = type(lang) == "table" and lang[1] == 1 and lang[2]
        local label = labels[index] or labels[defaultLanguage]
        local detail = wallet:owns(item) and (window:active() and " ✓" or "") or
            string.format(" · %d / %d", wallet:balance(), price or catalog[item][1])
        host:ui_text("ferris-window", label .. detail)
        host:ui_visible("ferris-buy", offered)
        if offered then host:ui_text("ferris-buy", "✓ " .. tostring(price)) end
    end
    return controller
end

function new_room_toolbar(host)
    local hidden, confirming, wasLocked = false, false, false
    local toolbar = {}

    local function showRoom(show, focus)
        hidden = not show
        host:ui_visible("room-interface", show)
        host:ui_visible("room-ui-restore", hidden)
        if focus then host:ui_focus(show and "room-ui-hide" or "room-ui-restore") end
    end

    local function confirmExit(show, focus)
        confirming = show
        host:ui_visible("room-exit-dialog", show)
        if focus then host:ui_focus(show and "room-exit-cancel" or "room-exit-open") end
    end

    function toolbar:update(locked)
        if wasLocked ~= locked then
            host:ui_visible("room-toolbar", not locked)
            wasLocked = locked
        end
        if locked then
            if confirming then confirmExit(false, false) end
            if hidden then showRoom(true, false) end
        elseif hidden then
            if host:pressed("room-ui-restore") then showRoom(true, true) end
        elseif confirming then
            if host:pressed("room-exit-cancel") or host:pressed("room-exit-dismiss")
                or host:pressed("room-exit-open") then
                confirmExit(false, true)
            end
        elseif host:pressed("room-ui-hide") then
            showRoom(false, true)
        elseif host:pressed("room-exit-open") then
            confirmExit(true, true)
        end
    end

    return toolbar
end

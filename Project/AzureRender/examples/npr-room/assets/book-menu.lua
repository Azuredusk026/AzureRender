function new_room_book_menu(host, books, language, labels)
    local open = false
    local menu = {}

    local function labelsChanged()
        host:ui_text("books-open", language:text(labels.category))
        host:ui_text("books-locked", language:text(labels.locked))
    end

    local function refresh()
        local available = books:canChoose()
        host:ui_visible("books-options", available)
        host:ui_visible("books-locked", not available)
        local selected = books:selection()
        for i = 1, 5 do
            host:ui_text("book-layout-" .. i, selected == "Book_" .. i and "✓ " .. i or tostring(i))
        end
    end

    function menu:close()
        if open then
            open = false
            host:ui_visible("books-panel", false)
        end
    end

    function menu:update(changed)
        if changed then labelsChanged() end
        if host:pressed("books-open") then
            open = not open
            host:ui_visible("books-panel", open)
            if open then refresh() end
        end
        if open then
            for i = 1, 5 do
                if host:pressed("book-layout-" .. i) then
                    books:choose("Book_" .. i)
                    refresh()
                end
            end
        end
    end

    labelsChanged()
    return menu
end

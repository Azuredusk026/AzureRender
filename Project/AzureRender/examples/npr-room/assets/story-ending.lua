function new_story_ending(host, config)
    local ending = {}
    local veil, credits = "story-ending-veil", "story-ending-credits"
    local phase, remaining, fadeClass, card
    local cards = config.cards or {}
    local cardSeconds = #cards > 0 and config.fadeIn + config.hold + config.fadeOut + config.gap or 0

    local function showCard()
        host:ui_text("story-ending-credit", cards[card])
        host:ui_class(credits, "story-ending-odd", card % 2 == 1)
        host:ui_class(credits, "story-ending-even", card % 2 == 0)
    end

    function ending:finish()
        if fadeClass then host:ui_class(veil, fadeClass, false) end
        phase, remaining, fadeClass, card = nil, nil, nil, nil
        host:ui_class(credits, "story-ending-odd", false)
        host:ui_class(credits, "story-ending-even", false)
        host:ui_visible(credits, false)
        host:ui_visible(veil, false)
    end

    function ending:begin()
        self:finish()
    end

    function ending:effect(row)
        if row.command == "BlackFadeOut" then
            if fadeClass then host:ui_class(veil, fadeClass, false) end
            fadeClass = "story-ending-fade-" .. row.row
            host:ui_visible(veil, true)
            host:ui_class(veil, fadeClass, true)
            phase, remaining = "fade", row.seconds
            return function() return phase ~= "fade" end
        elseif row.command == "StartEndCredits" then
            assert(cardSeconds > 0, "Ending credits have no registered cards")
            phase, remaining, card = "credits", cardSeconds, 1
            host:ui_visible(credits, true)
            showCard()
            return function() return phase ~= "credits" end
        elseif row.command == "FinishEndCredits" then
            self:finish()
        end
    end

    function ending:update(dt)
        if not remaining then return end
        remaining = remaining - dt
        while remaining <= 1e-9 do
            if phase == "fade" or card == #cards then
                if phase == "credits" then host:ui_visible(credits, false) end
                phase, remaining = nil, nil
                return
            end
            card = card + 1
            remaining = remaining + cardSeconds
            showCard()
        end
    end

    return ending
end

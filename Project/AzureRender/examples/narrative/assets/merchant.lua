-- The shop owns only its controls. The director owns the lease,
-- item parameters, selection, and all persistent values.
local function receipt(director, stock)
    local note = director:service("signals", "next", {})
    if note.active and note.topic == "receipt" and note.fields.sold then
        stock.notices = stock.notices + 1
        director:service("blackboard", "write", {values={notices=stock.notices}})
    end
end

function update()
    local director = self:find("director")
    local work = director:service("gameplay", "poll", {})
    if not work.ready then return end
    local prep = director:service("gameplay", "take", {})
    if prep.active and prep.handler == "trade.prepare" then
        director:service("blackboard", "write", {values={prepared=prep.params.item ~= ""}})
    end
    local stock = director:service("blackboard", "read", {}).values
    receipt(director, stock)
    self:ui_text("state", string.format("Coins %d   Receipts %d   Events %d",
        stock.coins, stock.notices, stock.events))
    if self:pressed("trade-signal") then
        director:service("signals", "publish", {topic="bell", fields={balance=stock.coins}})
    end

    self:ui_visible("shop", work.active)
    if not work.active then return end
    local price = work.params.price
    local chosen = work.state.selected
    if self:pressed("trade-select") then
        chosen = not chosen
        director:service("gameplay", "progress", {ticket=work.ticket, state={selected=chosen}})
    end
    local canBuy = stock.prepared and chosen and stock.coins >= price
    self:ui_text("price", string.format("%s   %d", work.params.item, price))
    self:ui_visible("trade-buy", canBuy)
    local buy = canBuy and self:pressed("trade-buy")
    if buy or self:pressed("trade-leave") then
        director:service("gameplay", "complete", {
            ticket=work.ticket, output=buy and "paid" or "cancel",
            fields={item=buy and work.params.item or "", paid=buy and price or 0},
            writes=buy and {coins=stock.coins-price, owned=true} or {}
        })
        self:ui_visible("shop", false)
    end
end

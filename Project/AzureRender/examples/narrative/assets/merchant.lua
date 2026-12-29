local function trade(frame, work)
    local item, price = work.params.item, work.params.price
    local chosen = work.state.selected
    if self:pressed("trade-select") then
        chosen = not chosen
        frame.progress({selected=chosen})
    end
    local canBuy = frame.values.prepared and chosen and frame.values.coins >= price
    self:ui_text("price", string.format("%s   %d", item, price))
    self:ui_visible("trade-buy", canBuy)
    local buy = canBuy and self:pressed("trade-buy")
    if buy or self:pressed("trade-leave") then
        return {
            output=buy and "paid" or "cancel",
            fields={item=buy and item or "", paid=buy and price or 0},
            writes=buy and {coins=frame.values.coins-price, owned=true} or {}
        }
    end
end

local function display(frame)
    local stock = frame.values
    self:ui_visible("shop", frame.active)
    self:ui_text("state", string.format("Coins %d   Receipts %d   Events %d",
        stock.coins, stock.notices, stock.events))
    if self:pressed("trade-signal") then
        frame.publish("bell", {balance=stock.coins})
    end
end

update = NarrativeModule.bind({
    director="director", update=display,
    invoke={["trade.prepare"]=function(_, event) return {prepared=event.params.item ~= ""} end},
    signals={receipt=function(frame, note)
        if note.fields.sold then frame.write({notices=frame.values.notices + 1}) end
    end},
    await={["trade.open"]=trade}
})

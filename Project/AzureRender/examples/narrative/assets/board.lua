local function add(values, key, amount)
    return {[key]=values[key]+amount}
end

local function play(frame, work)
    local points, goal = work.state.points, work.params.goal
    if self:pressed("board-leave") then return {output="leave", fields={points=points}} end
    if self:pressed("board-hit") then
        points = points + 1
        if points >= goal then
            return {output="win", fields={points=points}, writes={points=points}}
        end
        frame.progress({points=points})
    end
    self:ui_text("board-count", string.format("%s   %d / %d", work.input, points, goal))
end

update = NarrativeModule.bind({
    director="director",
    invoke={
        ["inventory.give"]=function(frame, event)
            local p = event.params
            local changes = add(frame.values, p.item, p.amount)
            if not p.silent then changes.notice = string.format("+%d %s", p.amount, p.item) end
            return changes
        end,
        ["stat.add"]=function(frame, event)
            local p = event.params
            return add(frame.values, p.stat, p.delta)
        end
    },
    await={["board.play"]=play},
    update=function(frame)
        self:ui_visible("board-panel", frame.active)
        local v = frame.values
        self:ui_text("board-state", string.format("Token %d   Key %d   Score %.1f   Points %d   %s",
            v.token, v.key, v.score, v.points, v.notice))
    end
})

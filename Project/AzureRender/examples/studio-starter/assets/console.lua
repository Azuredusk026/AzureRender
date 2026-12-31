-- Only the request carries progress. Loading a slot can replace it on any tick.
local function tune(frame, work)
    local count, power = work.state.count, work.state.power
    local target = work.params.target
    -- Saving and restoring own the tick, even when a pulse key is also held.
    local accepting = not self:pressed("vn-save") and not self:pressed("vn-load")
    if accepting and self:pressed("clear") then
        count, power = 0, 0
    elseif accepting and count < 3 then
        local pulse = self:pressed("pulse-short") and 1 or self:pressed("pulse-long") and 2 or 0
        if pulse > 0 then count, power = count + 1, power + pulse end
    elseif accepting and self:pressed("transmit") then
        local locked = power == target
        self:find("SFX"):try_audio_play()
        return {
            output=locked and "matched" or "missed",
            fields={power=power, locked=locked}, writes={power=power, locked=locked}
        }
    end
    if count ~= work.state.count or power ~= work.state.power then
        frame.progress({count=count, power=power})
        self:find("SFX"):try_audio_play()
    end
    self:ui_text("meter", string.format("信号  %d / %d     ·     脉冲  %d / 3", power, target, count))
    self:ui_text("hint", count < 3 and "组合三次脉冲，让信号恰好达到目标。" or
        power == target and "已对准航线。发出信标，等待回电。" or "信号偏离。可以重置，或按当前数值发送。")
    self:ui_visible("pulses", count < 3)
    self:ui_visible("transmit", count == 3)
end

update = NarrativeModule.bind({
    director="director",
    await={["beacon.tune"]=tune},
    update=function(frame)
        self:ui_visible("tuner", frame.active)
    end
})

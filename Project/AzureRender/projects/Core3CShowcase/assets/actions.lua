-- Project gestures own rotation until locomotion resumes.
local animator = "azure.animator"
local transform = "azure.transform"
function init()
    self.remaining = 0
end
function update(dt)
    local moving = self:action("move-left") or self:action("move-right") or
                   self:action("move-forward") or self:action("move-back")
    if self.remaining > 0 then
        self.remaining = self.remaining - dt
        if moving or not self:grounded() or self:pressed("jump") then
            self.remaining = 0
            self:set(animator, "state", "gait")
        elseif self.remaining <= 0 then
            local rotation = self:get(transform, "rotation")
            rotation[2] = (rotation[2] + self.yaw + 180) % 360 - 180
            self:set(transform, "rotation", rotation)
            self:set(animator, "state", "gait")
        end
    elseif not moving and self:grounded() and not self:pressed("jump") then
        local left = self:pressed("turn-left")
        if left or self:pressed("turn-right") then
            self.remaining, self.yaw = 1.67, left and -180 or 180
            self:set(animator, "state", left and "turn-left" or "turn-right")
        end
    end
end

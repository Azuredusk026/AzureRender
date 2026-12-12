local animator = "azure.animator"
local transform = "azure.transform"
local duration = 1.67

function init()
    self.turn = 0
end

function update(dt)
    local moving = self:action("move-left") or self:action("move-right") or
                   self:action("move-forward") or self:action("move-back")
    if moving or not self:grounded() or self:pressed("jump") then
        if self.turn ~= 0 then
            self.turn = 0
            self:set(animator, "state", "gait")
        end
        return
    end
    if self.turn == 0 then
        local left = self:pressed("turn-left")
        if not left and not self:pressed("turn-right") then return end
        self.startYaw = self:get(transform, "rotation")[2]
        self.turn = left and -180 or 180
        self.elapsed = 0
        self:set(animator, "state", left and "turn-left" or "turn-right")
    end
    self.elapsed = self.elapsed + dt
    local u = math.min(self.elapsed / duration, 1)
    local rotation = self:get(transform, "rotation")
    rotation[2] = self.startYaw + self.turn * u * u * (3 - 2 * u)
    self:set(transform, "rotation", rotation)
    if u >= 1 then
        self.turn = 0
        self:set(animator, "state", "gait")
    end
end

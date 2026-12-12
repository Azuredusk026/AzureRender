-- Gesture choices are application policy. The runtime retains physics and gait sampling.
local animator = "azure.animator"
local transform = "azure.transform"
local function state(name)
    self:set(animator, "state", name)
end
local function gesture(name, duration, yaw)
    self:set(animator, "locomotion", false)
    state(name)
    self.remaining = duration
    self.yaw = yaw
end
local function resume()
    state("idle")
    self:set(animator, "locomotion", true)
    self.remaining, self.yaw, self.airborne = 0, 0, false
end
function init()
    self.remaining, self.yaw, self.airborne = 0, 0, false
end
function update(dt)
    local moving = self:action("move-left") or self:action("move-right") or
                   self:action("move-forward") or self:action("move-back")
    local grounded = self:grounded()
    if grounded and self:pressed("jump") then
        gesture("jump-start", 0, 0)
        self.airborne = true
        self.leftGround, self.takeoffWait = false, .15
    elseif self.airborne then
        if not grounded then
            self.leftGround = true
        elseif self.leftGround then
            self.leftGround, self.airborne = false, false
            gesture("jump-land", .35, 0)
        else
            self.takeoffWait = self.takeoffWait - dt
            if self.takeoffWait <= 0 then resume() end
        end
    elseif self.remaining > 0 then
        self.remaining = self.remaining - dt
        if self.remaining <= 0 or (moving and self.yaw ~= 0) then
            if self.yaw ~= 0 and self.remaining <= 0 then
                local rotation = self:get(transform, "rotation")
                rotation[2] = (rotation[2] + self.yaw + 180) % 360 - 180
                self:set(transform, "rotation", rotation)
            end
            resume()
        end
    elseif grounded and not moving then
        if self:pressed("turn-left") then
            gesture("turn-left", 1.67, -180)
        elseif self:pressed("turn-right") then
            gesture("turn-right", 1.67, 180)
        end
    end
end

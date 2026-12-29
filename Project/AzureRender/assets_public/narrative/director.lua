-- Generic input adapter for projects using the narrative scene service.
-- The bound data set supplies the graph, command catalog and presentation.
local started = false

function update(dt)
    local status
    if not started then
        status = self:service("narrative", "open", {})
        started = true
    elseif self:pressed("vn-save") then
        status = self:service("narrative", "save", {slot="manual"})
    elseif self:pressed("vn-load") then
        status = self:service("narrative", "load", {slot="manual"})
    else
        status = self:service("narrative", "step", {
            seconds=dt, next=self:pressed("vn-next"), select=self:pressed("vn-choose")
        })
    end
    if editor_watch then
        editor_watch.story = {node=status.node, seconds=status.time, frozen=status.waiting}
    end
end

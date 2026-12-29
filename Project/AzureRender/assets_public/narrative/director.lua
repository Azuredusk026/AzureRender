-- Generic input adapter for projects using the narrative scene service.
-- The bound data set supplies the graph, command catalog and presentation.
local started = false

function update(dt)
    local command, args = "step", {}
    if not started then
        command = "open"
    elseif self:pressed("vn-save") then
        command, args.slot = "save", "manual"
    elseif self:pressed("vn-load") then
        command, args.slot = "load", "manual"
    else
        args.seconds, args.next, args.select = dt, self:pressed("vn-next"), self:pressed("vn-choose")
    end
    args.inspect = editor_watch ~= nil
    local status = self:service("narrative", command, args)
    started = true
    if editor_watch then
        editor_watch.story = {node=status.node, seconds=status.time, frozen=status.waiting}
        editor_watch.variables = status.variables
    end
end

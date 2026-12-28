-- Auxiliary build scenes share the same protocol, including the empty transition stage.
local flow=datasets.flow
local service
function update(dt)
    if not service then
        local profile=Progress.open(self,flow.slot,flow.economy)
        service=SceneFlow.load(self,flow,profile,datasets.master)
    end
    service.step(dt)
end

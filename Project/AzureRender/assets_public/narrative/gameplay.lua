-- Load in a module's own script environment. No module state or lease is
-- retained across updates. The scene service owns the resumable request.
NarrativeModule = {}

local function dispatch(methods, name, frame, message)
    local run = methods and methods[name]
    assert(type(run) == "function", "Unbound gameplay handler " .. name)
    return run(frame, message)
end

-- Fixed message budget per inbox. A handler publishing another signal
-- cannot recursively enter another script or monopolise the update.
local function drain(director, frame, channel, operation, handlers, key)
    if not handlers then return end
    for i = 1, 8 do
        local message = director:service(channel, operation, {})
        if not message.active then break end
        local writes = dispatch(handlers, message[key], frame, message)
        if writes then frame.write(writes) end
    end
end

function NarrativeModule.bind(spec)
    assert(type(spec.director) == "string", "Missing director name")
    local current
    return function(dt)
        current = nil
        local director = assert(self:find(spec.director), "Missing director " .. spec.director)
        local work = director:service("gameplay", "poll", {})
        if not work.ready then return end
        local frame = {dt=dt, active=work.active, values=director:service("blackboard", "read", {}).values}
        current = frame
        function frame.write(writes)
            assert(current == frame, "Expired gameplay frame")
            director:service("blackboard", "write", {values=writes})
            for name, value in pairs(writes) do
                if frame.values[name] ~= nil then frame.values[name] = value end
            end
        end
        function frame.publish(topic, fields)
            assert(current == frame, "Expired gameplay frame")
            director:service("signals", "publish", {topic=topic, fields=fields})
        end
        drain(director, frame, "gameplay", "take", spec.invoke, "handler")
        drain(director, frame, "signals", "next", spec.signals, "topic")
        if work.active then
            function frame.progress(state)
                assert(current == frame and frame.active, "No active gameplay frame")
                director:service("gameplay", "progress", {ticket=work.ticket, state=state})
            end
            local reply = dispatch(spec.await, work.handler, frame, work)
            if reply then
                director:service("gameplay", "complete", {
                    ticket=work.ticket, output=reply.output, fields=reply.fields, writes=reply.writes
                })
                frame.active = false
                frame.values = director:service("blackboard", "read", {}).values
            end
        end
        if spec.update then spec.update(frame) end
        current = nil
    end
end

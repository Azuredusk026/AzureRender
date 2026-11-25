local standardUpdate, observed, sampleAge, chunkIndex, batch = update, nil, 0, 0, {}
local entered, parts, generation = false, {}, 0
local function propPose()
    local values = {}
    for i,node in ipairs(parts) do
        values[i]={node:get("azure.transform","translation"),node:get("azure.transform","rotation"),
                   node:get("azure.transform","scale")}
    end
    return values
end
local function record(tag)
    batch[#batch+1] = {tag,sampleAge,propPose()}
    if #batch>=32 or tag=="end" then
        self:write_save("prop-frames-"..generation.."-"..chunkIndex,batch)
        chunkIndex,batch=chunkIndex+1,{}
    end
end
function update(dt)
    standardUpdate(dt)
    if not entered then
        for _,id in ipairs(propObserveIds) do parts[#parts+1]=assert(self:find(id)) end
        generation=math.floor((self:read_save("prop-session") or {0})[1])+1
        self:write_save("prop-session",{generation})
        self:write_save("prop-enter",propPose())
        entered=true
    end
    local selected
    for _,action in ipairs({"open","close","reopen","early","interrupt"}) do
        if self:pressed("prop-test-"..action) then selected=action end
    end
    if selected then
        observed,sampleAge=selected,0
        dispatchPropAction(selected=="close" and "Wild001_Motion9_CloseWindow" or "Wild001_Motion8_OpenWindow")
    elseif observed then
        sampleAge=sampleAge+dt
    end
    if observed then
        record(observed)
        local short=(observed=="early" and sampleAge>=.1) or (observed=="interrupt" and sampleAge>=5)
        if short then dispatchPropAction("idle") end
        if short or sampleAge>=10 then
            record("end")
            self:write_save("prop-done-"..observed,{sampleAge,propPose()})
            observed=nil
        end
    end
end

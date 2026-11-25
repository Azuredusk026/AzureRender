local traceRow, traceTick, tracePart, traceBuffer = 0, 0, 0, {}
local function recordPerformance(host, speaking, playing, dt, keys, clock)
    if traceRow == 0 then return end
    local face = host:find("heroine-face"):get("azure.animator","expression")
    local body = host:find("heroine-body"):get("azure.animator","expression")
    local weights, joints, offsets = {}, {}, {}
    for name,value in face:gmatch('"targetId":"([^"]+)","weight":([%+%-%.%deE]+)') do
        weights[name] = tonumber(value)
    end
    for path,rotation in body:gmatch('"path":"([^"]+)","rotation":%[([^%]]+)%]') do
        joints[#joints+1] = {path:match("([^/]+)$"),rotation}
    end
    for values in body:gmatch('"offset":%[([^%]]+)%]') do offsets[#offsets+1]=values end
    local row={traceTick,traceRow,speaking==true,playing,#joints,offsets,joints}
    for _,n in ipairs({"Eye_blink","Eye_blink_L","Eye_blink_R","Eye_look_right","Mouth_a","Mouth_anger2"}) do
        row[#row+1]=weights["blendShape1."..n] or false
    end
    local packed={}
    for index,key in ipairs(keys) do packed[index]=weights[key:sub(2,-2)] or false end
    row[#row+1]=packed
    local additive={}
    for name in face:gmatch('"targetId":"([^"]+)","weight":[%+%-%.%deE]+,"additive":true') do
        additive[#additive+1]=name
    end
    row[#row+1]=additive
    local faceJoints,faceOffsets={},{}
    for path,rotation in face:gmatch('"path":"([^"]+)","rotation":%[([^%]]+)%]') do
        faceJoints[#faceJoints+1]={path:match("([^/]+)$"),rotation}
    end
    for values in face:gmatch('"offset":%[([^%]]+)%]') do faceOffsets[#faceOffsets+1]=values end
    row[#row+1]=faceJoints
    row[#row+1]=faceOffsets
    local hipsTranslation
    for path,translation in body:gmatch('"path":"([^"]+)","rotation":%[[^%]]+%],"translation":%[([^%]]+)%]') do
        if path:match("/Character_Hips$") then hipsTranslation=translation end
    end
    row[#row+1]=hipsTranslation or false
    row[#row+1]=clock
    row[#row+1]=dt
    traceTick=traceTick+1
    traceBuffer[#traceBuffer+1]=row
    if #traceBuffer>=16 or not playing then
        host:write_save("penguin-trace-"..tracePart,traceBuffer)
        tracePart=tracePart+1
        traceBuffer={}
    end
end

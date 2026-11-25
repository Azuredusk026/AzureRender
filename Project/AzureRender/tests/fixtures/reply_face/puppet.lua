-- The two glTF morph targets raise the eyebrows and open the jaw.
local function constant(value) return {seconds=1, loop=true, curves={{1,value}}} end
local neutral = constant(0)
local function talking(peak)
    local times = {0, .09, .17, .29, .40}
    local flat = {0, 0, 0, 0, 0}
    return {seconds=.4, loop=true, curves={{2,{times,{0,peak,peak*.28,peak*.85,0},flat,flat,{}}}}}
end
local closed = {seconds=1, loop=true, curves={{2,0}}}
local expressions = {[0]=neutral, [1]=constant(.24), [4]=constant(.72), [7]=constant(.95)}
local jaw = {paper=talking(.80), ink=talking(.44), neutral=talking(.60)}
local step, actor, speaker, face, lips, current
local selected, records, tick, wasPlaying = nil, {}, 0, false

local function record()
    self:write_save("puppet-events", {1, records})
end

local function setup()
    actor = assert(self:find("puppet"))
    speaker = assert(self:find("room-voice"))
    responses = {}
    for _, row in ipairs(catalog) do
        local asset = assert(self:find(row.id)):get("azure.audio-source","asset")
        responses[#responses+1] = {asset,row.label,assert(durations[asset]),row.delay,row.hold,
            faceMotion=row.expression, moveMouth=row.mouth, id=row.id}
    end
    local driver = {}
    function driver:begin()
        if face then return end
        face = story_face_layer(neutral, function() return .25 end)
        lips = story_face_layer(closed, function(track) return track == closed and .25 or .10 end)
    end
    function driver:expression(row)
        current = row
        if row.faceMotion >= 0 then face.wanted = assert(expressions[row.faceMotion]) end
        selected = {row.id,tick,0,0,0,"",0}
        records[#records+1] = selected
        record()
    end
    function driver:voice(playing)
        lips.wanted = playing and jaw[current.id] or closed
        if playing ~= wasPlaying then
            if playing then
                selected[3], selected[6] = tick, speaker:get("azure.audio-source","asset")
            else
                selected[4], selected[7] = tick, speaker:audio_position()
            end
            wasPlaying = playing
            record()
        end
    end
    function driver:finish()
        face.wanted, lips.wanted = neutral, closed
        selected[5] = tick
        record()
    end
    function driver:update(dt)
        if not face then return end
        face:advance(dt)
        lips:advance(dt)
        local weights = {}
        apply_story_face_layer(face,{0,0},weights)
        apply_story_face_layer(lips,{0,0},weights)
        actor:set("azure.animator","morph0",weights[1])
        local opening = weights[2]
        assert(opening >= -1e-7 and opening <= 1 + 1e-7, "Jaw curve outside normalized range")
        actor:set("azure.animator","morph1",math.max(0, math.min(1, opening)))
    end
    step = new_room_voice(nil,nil,driver)
end

function update(dt)
    tick = tick + 1
    if not step then setup() end
    step(dt,true,false,false,false,false)
end

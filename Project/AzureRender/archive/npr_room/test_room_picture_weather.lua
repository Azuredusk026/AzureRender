do
    local active, expected, count = false, "Day", 0
    local data = {}
    self = {}
    local entities={}
    function self:find(id)
        if id == "story-ambient-2063" then
            return {get=function(_, name, key)
                assert(name=="azure.task-state" and key=="started")
                return active
            end}
        end
        if not entities[id] then
            local entity={}
            function entity:set(kind,field,value)
                if not data[id] then data[id]={} end
                data[id][kind.."."..field]=value
            end
            function entity:get(kind,field)
                return data[id] and data[id][kind.."."..field]
            end
            entities[id]=entity
        end
        return entities[id]
    end
    local state={["room-sky"]={1,"Day"}}
    function self:read_save(name) return state[name] end
    function self:try_write_save() count=count+1 return false end
    function self:pressed(name) return active and name=="window-time-switch" end
    function self:ui_text() end
    init()
    local function phase(b, target)
        active=b
        update(1/60)
        assert(sequence[selected]==target and state["room-sky"][2]=="Day" and count==0)
        for mode,ids in pairs(authoredLightGroups) do
            for _,id in ipairs(ids) do
                assert(data[id]["azure.light-control.enabled"]==(mode==target))
            end
        end
    end
    phase(false,"Day")
    local a,b="exchange-node-17948423897005101-286","room-plain-mug-desk"
    local function desk(id, v) self:find(id):set("azure.renderable","visible",v) end
    local function occlusion() return data["room-night-occlusion-cup"]["azure.renderable.visible"] end
    for _,case in ipairs({{false,false},{false,true},{true,false}}) do
        desk(a,case[1])
        desk(b,case[2])
        phase(true,"Night")
        assert(occlusion()==(case[1] or case[2]))
        phase(false,"Day")
        assert(occlusion()==false)
    end
    phase(true,"Night")
    phase(false,"Day")
    state["room-window-selection"]={1,"reference-window-12"}
    phase(false,"Sunset")
    phase(true,"Night")
    phase(false,"Sunset")
end

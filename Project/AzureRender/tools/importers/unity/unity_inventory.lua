-- Form state is local to each generated menu. The shared account owns access and purchases.
local view, data = datasets.canvas, datasets.master
local inv = view.inventory
local function label(key) return Account.text(inv.messages[key]) end
local function chapter(id)
    for index,g in ipairs(data.chapters) do
        if g.id==id then
            local fields={}
            for _,key in ipairs({g.title or "",g.subtitle or ""}) do
                if key~="" and key~="0" and key~="None" and (not data.text or data.text[key]) then
                    fields[#fields+1]=Account.text(key)
                end
            end
            if #fields>0 then return table.concat(fields,"  ") end
            for _,shelf in pairs(view.novel and view.novel.shelves or {}) do
                for _,i in ipairs(shelf.chapters) do
                    if i==index then return Account.text(shelf.title).."  "..tostring(g.episode) end
                end
            end
        end
    end
    return label("locked")
end

Inventory = {}
function Inventory.action(kind, row)
    if Account.profile.permitted(kind,row) then return nil end
    if row.access.kind=="purchase" then return label("buy").."  "..row.access.price, label("buy") end
    return label("locked"), chapter(row.access.chapter)
end

function Inventory.buy(kind,row)
    if row.access.kind~="purchase" then return label("locked") end
    if Account.profile.points()<row.access.price then return label("insufficient") end
    if not Account.profile.purchase(kind,row) then return label("failure") end
    Account.audio.cue("buy")
    return label("success")
end

function Inventory.draw(menu,rows,chosen,getCard)
    local prefix=menu.id.."-"
    local pages=math.max(1,math.ceil(#rows/12))
    menu.page=(menu.page-1)%pages+1
    self:ui_text(prefix.."page",string.format("%d / %d",menu.page,pages))
    self:ui_text(prefix.."points",string.format("%s %d",label("points"),Account.profile.points()))
    for i=1,12 do
        local row=rows[(menu.page-1)*12+i]
        local id=prefix.."choice-"..i
        self:ui_visible(id,row~=nil)
        if row then
            local icon,text,active,locked = getCard(row)
            self:ui_image(id.."-icon",icon)
            self:ui_text(id.."-name",text)
            self:ui_class(id,"selected",row==chosen)
            self:ui_class(id,"active",active==true)
            self:ui_class(id,"locked",locked)
        end
    end
end

function Inventory.detail(menu,value,action,detail,adjustable)
    local prefix=menu.id.."-"
    self:ui_text(prefix.."value",value)
    self:ui_text(prefix.."accept",action)
    self:ui_text(prefix.."detail",detail)
    for _,id in ipairs({"up","down"}) do self:ui_class(prefix..id,"boundary",not adjustable) end
end

function Inventory.restricted(menu,row)
    local op,detail
    if row then op,detail=Inventory.action("environments",row) end
    Inventory.detail(menu,"–",op or "–",detail or label("failure"),false)
    menu.choice=nil
end

local function setup(menu,category)
    local rows,times={},{}
    for _,id in ipairs(inv.periods) do times[id]=true end
    for _,item in ipairs(data.environments) do
        if (category=="sound" and item.loop) or
            (category=="windows" and item.window and not times[string.lower(item.key)]) then
            rows[#rows+1]=item
        end
    end
    if category=="sound" and Account.scenery then
        for _,row in ipairs(data.environments) do
            if row.sequence then rows[#rows+1]=row end
        end
    end
    menu.category,menu.rows,menu.page,menu.choice=category,rows,1,nil
    self:ui_class(menu.id.."-windows","selected",category=="windows")
    self:ui_class(menu.id.."-sound","selected",category=="sound")
end

function Account.environment(menu,item)
    local profile,audio,scene=Account.profile,Account.audio,Account.scenery
    local function level(row,v)
        if scene then return scene.level(row,v) end
        return audio.level(row.loop,v)
    end
    local function audible(row)
        if scene then return scene.audible(row) end
        return audio.active(row.loop)
    end
    if not menu.rows then setup(menu,"sound") end
    local message
    local chosen=menu.choice
    if item then
        if item.op=="catalog" then
            setup(menu,item.value)
            chosen=nil
        elseif item.op=="page" then
            menu.page=menu.page+item.value
            chosen=nil
        elseif item.op=="select" then
            chosen=menu.rows[(menu.page-1)*12+item.value]
        end
        if chosen then
            local allowed=profile.permitted("environments",chosen)
            if item.op=="accept" and not allowed then
                if scene and chosen.window and chosen.access.kind=="purchase" then
                    if profile.points()<chosen.access.price then message=label("insufficient")
                    elseif scene.select(chosen,true,true) then
                        audio.cue("buy")
                        message=label("success")
                        if view.novel then
                            for _,i in ipairs(view.novel.signals.scenery or {}) do
                                local book=data.chapters[i]
                                if book.content=="PurchaseEnvironment" and book.args[1]==chosen.key then
                                    message=message.."   "..Account.text(book.title).."  "..Account.text(book.subtitle)
                                    break
                                end
                            end
                        end
                    else message=label("failure") end
                else message=Inventory.buy("environments",chosen) end
            elseif allowed and (item.op=="select" or item.op=="accept") then
                if menu.category=="sound" then
                    local ok
                    if scene then ok=scene.sound(chosen) else ok=audio.toggle(chosen.loop) end
                    if not ok then message=label("failure") end
                elseif not scene or not scene.select(chosen,item.op=="select") then
                    message=label("unavailable")
                end
            elseif allowed and item.op=="delta" and menu.category=="sound" then
                local volume=math.min(100,math.max(0,level(chosen)+item.value*10))
                if not level(chosen,volume) then message=label("failure") end
            end
        end
    end
    menu.choice=chosen
    Inventory.draw(menu,menu.rows,chosen,function(row)
        local on=menu.category=="sound" and audible(row)
            or menu.category=="windows" and scene and scene.current()==row.key
        local locked=not profile.permitted("environments",row)
        local name=Account.text(row.label)
        if on then name="• "..name end
        return inv.environments[row.key],name,on,locked
    end)
    if not chosen then Inventory.detail(menu,"–","–",label("select"),false) return end
    local op,detail=Inventory.action("environments",chosen)
    local adjustable=not op and menu.category=="sound"
    local value=adjustable and string.format("%d%%",level(chosen)) or "–"
    local action=op or (adjustable and label(audible(chosen) and "off" or "on") or label("apply"))
    if not op and scene and not adjustable then
        action=label("picture").."  "..label(scene.current()==chosen.key and "off" or "on")
    end
    local text=Account.text(chosen.label)
    if message or detail then text=text.."   "..(message or detail) end
    Inventory.detail(menu,value,action,text,adjustable)
end

local function wardrobe(menu)
    menu.lists,menu.page,menu.pieces,menu.numbers={},1,{},{}
    local order={}
    for _,slot in ipairs(data.slots) do menu.lists[slot.id]={} end
    for _,skin in ipairs(data.skins) do
        local list=menu.lists[skin.slot]
        local series=order[skin.slot]
        if not series then series={size=0} order[skin.slot]=series end
        if not series[skin.model] then
            series.size=series.size+1
            series[skin.model]={number=series.size,count=0}
        end
        local model=series[skin.model]
        model.count=model.count+1
        list[#list+1]=skin
        menu.pieces[skin.key]=skin
        menu.numbers[skin.key]=string.format("%02d",model.number)..string.char(64+model.count)
    end
end

function Account.equipment(menu,item)
    local profile,gear=Account.profile,Account.gear
    if not menu.lists then wardrobe(menu) end
    local p=menu.id.."-"
    local target,choice,message=menu.group,menu.choice,nil
    if item then
        if item.op=="page" then
            menu.page=menu.page+item.value
            choice=nil
        elseif item.op=="back" then
            menu.page,target,choice=1,nil,nil
        elseif item.op=="select" then
            local index=(menu.page-1)*12+item.value
            if not target then
                target,menu.page=data.slots[index],1
                choice=nil
            else
                choice=menu.lists[target.id][index]
                if choice and profile.permitted("skins",choice) then
                    if gear.equip(choice) then Account.audio.cue("select") else message=label("failure") end
                end
            end
        elseif target and item.op=="remove" and gear.optional(target.id) then
            if gear.remove(target.id) then choice=nil Account.audio.cue("select") else message=label("failure") end
        elseif target and item.op=="accept" and choice then
            if profile.permitted("skins",choice) then
                if not gear.equip(choice) then message=label("failure") end
            elseif choice.access.kind~="purchase" then message=label("locked")
            elseif profile.points()<choice.access.price then message=label("insufficient")
            elseif gear.equip(choice,true) then
                Account.audio.cue("buy")
                message=label("success")
            else message=label("failure") end
        end
    end
    menu.group,menu.choice=target,choice
    local current=target and gear.active(target.id)
    local rows=target and menu.lists[target.id] or data.slots
    local off=not target or not gear.optional(target.id) or current==""
    self:ui_class(p.."remove","boundary",off)
    self:ui_class(p.."back","boundary",not target)
    self:ui_text(p.."slot",target and Account.text(target.label) or label("shop"))
    self:ui_text(p.."current",menu.numbers[current] or "")
    Inventory.draw(menu,rows,choice,function(row)
        if not target then
            local skin=menu.pieces[gear.active(row.id)] or menu.lists[row.id][1]
            return inv.skins[skin.key],Account.text(row.label),false,false
        end
        local name=menu.numbers[row.key]
        local wearing=row.key==current
        local locked=not profile.permitted("skins",row)
        if locked and row.access.kind=="purchase" then name=name.."  "..row.access.price..label("points") end
        return inv.skins[row.key],wearing and "• "..name or name,wearing,locked
    end)
    if not choice then
        Inventory.detail(menu,"–","–",message or label("selectEquipment"),false)
        return
    end
    local op,detail=Inventory.action("skins",choice)
    local title=Account.text(target.label).."  "..menu.numbers[choice.key]
    if message or detail then title=title.."    "..(message or detail) end
    Inventory.detail(menu,menu.numbers[choice.key],op or label("apply"),title,false)
end

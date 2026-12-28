-- One controller per mounted Canvas. All ids and transitions come from its table.
local view = datasets.canvas
local open = nil

local function clicked(id)
    return self:pressed("ui.click:" .. id)
end

local function showMenu(nextMenu)
    if open then
        self:ui_visible(open.id, false)
        if open.edit then
            self:ui_visible(open.edit, false)
            self:ui_visible(open.summary, true)
        end
    end
    open = nextMenu
    if open then
        self:ui_visible(open.id, true)
        if open.edit then
            self:ui_visible(open.edit, true)
            self:ui_visible(open.summary, false)
        end
    end
end

local function selectItem(item)
    if item.op == "toggle" then
        item.hidden = not item.hidden
        self:ui_visible(item.value, not item.hidden)
        self:ui_class(item.id, "selected", item.hidden)
    end
end

function update(dt)
    if self:pressed("ui.close") then showMenu(nil) end
    for _, switch in ipairs(view.switches) do
        if clicked(switch.trigger) then
            showMenu(nil)
            for _, id in ipairs(switch.hide) do self:ui_visible(id, false) end
            for _, id in ipairs(switch.show) do self:ui_visible(id, true) end
        end
    end
    for _, menu in ipairs(view.menus) do
        if clicked(menu.trigger) then
            if open == menu then showMenu(nil) else showMenu(menu) end
            break
        end
    end
    if open then
        for _, item in ipairs(open.items) do
            if clicked(item.id) then selectItem(item) end
        end
    end
end

local basic, paid, reward = "MugCup_1", "Cup_2A", "MugCup_2"
local group = "smalltalk_01"
local wallet, active, page

local function progress()
    local saved = self:read_save("room-unlocks")
    if saved == nil then return {1, {}, {}, {}} end
    if type(saved) == "table" and saved[1] == 1 and type(saved[2]) == "table" then return saved end
end

local function completed(saved)
    if not saved then return false end
    for _, id in ipairs(saved[2]) do
        if id == group then return true end
    end
    return false
end

local function available(skin)
    return skin == basic or (skin == paid and wallet:owns(paid)) or (skin == reward and completed(progress()))
end

local function display(skin)
    for _, id in ipairs({basic, paid, reward}) do
        self:find(id):set("azure.renderable", "visible", id == skin)
    end
    active = skin
    self:ui_text("active", skin)
end

local function equip(skin)
    if not available(skin) then
        self:ui_text("status", skin == reward and "Finish the conversation" or "Purchase required")
        return
    end
    if active ~= skin and not self:try_write_save("desk-cup", {1, skin}) then
        self:ui_text("status", "Could not save selection")
        return
    end
    display(skin)
    self:ui_text("status", "Cup selected")
end

local function showPage(nextPage)
    page = nextPage
    for _, id in ipairs({"desk", "paid", "basic", "reward", "read"}) do
        self:ui_visible(id, page == 0)
    end
    self:ui_visible("turn-page", page == 1)
    self:ui_visible("finish", page == 2)
    self:ui_visible("leave", page ~= 0)
    self:ui_visible("story-line", page ~= 0)
    if page ~= 0 then
        self:ui_text("story-line", page == 1 and "I found your pencil." or "Keep it for your next sketch.")
    end
end

function update()
    if not wallet then
        wallet = new_room_wallet(self, {[paid] = {3000, ""}})
        local saved = self:read_save("desk-cup")
        display(type(saved) == "table" and saved[1] == 1 and available(saved[2]) and saved[2] or basic)
        self:ui_text("balance", string.format("Points: %d", wallet:balance()))
        self:ui_text("paid", "Purchased cup")
        self:ui_visible("shop", false)
        self:ui_visible("confirm", false)
        self:ui_visible("unavailable", false)
        showPage(0)
    end
    if page ~= 0 then
        if self:pressed("leave") then
            showPage(0)
            self:ui_text("status", "Left conversation")
        elseif page == 1 and self:pressed("turn-page") then
            showPage(2)
        elseif page == 2 and self:pressed("finish") then
            local saved = progress()
            if not saved then
                self:ui_text("status", "Could not save progress")
                return
            end
            if not completed(saved) then
                saved[2][#saved[2]+1] = group
                if not self:try_write_save("room-unlocks", saved) then
                    self:ui_text("status", "Could not save progress")
                    return
                end
            end
            showPage(0)
            self:ui_text("status", "Read complete")
        end
    elseif self:pressed("desk") then
        self:ui_visible("shop", true)
        self:ui_text("status", "Choose a cup")
    elseif self:pressed("read") then
        showPage(1)
    elseif self:pressed("reward") then
        equip(reward)
    elseif self:pressed("paid") then
        equip(paid)
    elseif self:pressed("basic") then
        equip(basic)
    end
end

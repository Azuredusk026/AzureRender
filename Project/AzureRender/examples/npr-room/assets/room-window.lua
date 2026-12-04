function new_room_window(host, name, node, available, initial)
    local slot = "room-windows"
    local window, active = {}, false
    local show = node
    if type(node) == "string" then
        local renderable = assert(host:find(node))
        show = function(value) renderable:set("azure.renderable", "visible", value) end
    end

    local function read()
        local saved = host:read_save(slot)
        if saved == nil then return {} end
        if type(saved) ~= "table" or saved[1] ~= 1 or type(saved[2]) ~= "table" then return nil end
        local result = {}
        for _, row in ipairs(saved[2]) do
            if type(row) ~= "table" or type(row[1]) ~= "string" or type(row[2]) ~= "boolean"
                or result[row[1]] ~= nil then return nil end
            result[row[1]] = row[2]
        end
        return result
    end

    local function present(value)
        active = value
        show(value)
    end

    function window:active()
        return active
    end

    function window:restore()
        local saved = read()
        local preferred = saved and saved[name]
        if preferred == nil then preferred = initial() end
        present(available() and preferred == true)
    end

    function window:set(value)
        if not available() then return false end
        local current = read()
        if not current then return false end
        current[name] = value
        local rows = {}
        for key, visible in pairs(current) do rows[#rows + 1] = {key, visible} end
        table.sort(rows, function(a, b) return a[1] < b[1] end)
        if not host:try_write_save(slot, {1, rows}) then return false end
        present(value)
        return true
    end

    window:restore()
    return window
end

function new_room_window_catalog(host, slot, options)
    local catalog, byId, nodes = {}, {}, {}
    local selected
    for index, option in ipairs(options) do
        assert(type(option.id) == "string" and option.id ~= "" and not byId[option.id])
        local entry = {index = index, id = option.id, available = option.available, displays = {}}
        catalog[index], byId[option.id] = entry, entry
        for _, node in ipairs(option.nodes) do
            assert(not nodes[node], "A window renderer can belong to only one catalog entry")
            nodes[node] = true
            entry.displays[#entry.displays + 1] = assert(host:find(node))
        end
    end
    assert(#catalog > 0, "Expected a default window view")
    local controller = {}

    local function available(entry)
        return entry and (not entry.available or entry.available())
    end

    local function present(entry)
        for _, option in ipairs(catalog) do
            for _, display in ipairs(option.displays) do
                display:set("azure.renderable", "visible", option == entry)
            end
        end
        selected = entry
    end

    local function read()
        local saved = host:read_save(slot)
        if saved == nil then return nil, true end
        if type(saved) ~= "table" or saved[1] ~= 1 or type(saved[2]) ~= "string" then return nil, false end
        return byId[saved[2]], true
    end

    function controller:active()
        return selected and selected.id
    end

    function controller:restore()
        local preferred = read()
        if available(preferred) then
            present(preferred)
            return
        end
        for _, option in ipairs(catalog) do
            if available(option) then
                present(option)
                return
            end
        end
        present(nil)
    end

    function controller:select(id)
        local entry = byId[id]
        if not available(entry) then return false end
        if entry == selected then return true end
        local _, writable = read()
        if not writable or not host:try_write_save(slot, {1, id}) then return false end
        present(entry)
        return true
    end

    function controller:cycle()
        local index = selected and selected.index or 0
        for offset = 1, #catalog do
            local entry = catalog[(index + offset - 1) % #catalog + 1]
            if entry ~= selected and available(entry) then return self:select(entry.id) end
        end
        return false
    end

    controller:restore()
    return controller
end

local room_catalog
init = function()
    local views = {
        {id = "open-sky", nodes = {"room-window-open-sky"}},
        {id = "coastal-horizon", nodes = {"room-window-coastal-horizon"}},
    }
    for _, view in ipairs(room_window_catalog_additions or {}) do
        views[#views + 1] = view
    end
    room_catalog = new_room_window_catalog(self, "room-window-selection", views)
end

update = function(_delta)
    if self:pressed("room-cycle-window-view") then room_catalog:cycle() end
end

-- One controller per mounted Canvas. All ids and transitions come from its table.
local view = datasets.canvas
local open = nil
local curtain,arrival
local inputRole="rest"
local locale = view.locale
local lastMinute = ""

local function clock(force)
    if not view.clock then return end
    local now = self:local_datetime():sub(1, 12)
    if not force and now == lastMinute then return end
    lastMinute = now
    local date = now:sub(1, 4) .. "/" .. now:sub(5, 6) .. "/" .. now:sub(7, 8)
    self:ui_text(view.clock.date, date)
    local hours, minutes = now:sub(9, 10), now:sub(11, 12)
    local display = hours .. ":" .. minutes
    if view.account and Account.setting("clock", 0) == 1 then
        display = string.format("%02d:%s %s",(tonumber(hours) - 1) % 12 + 1, minutes,
                                tonumber(hours) >= 12 and "PM" or "AM")
    end
    self:ui_text(view.clock.time, display)
end

local function changeLanguage(language)
    locale = language
    view.locale = language
    for id, values in pairs(view.labels) do self:ui_text(id, values[locale]) end
    for _, menu in ipairs(view.menus) do
        for _, item in ipairs(menu.items) do
            if item.op == "locale" then self:ui_class(item.id, "selected", item.value == locale) end
        end
    end
    lastMinute = ""
    if view.timers then timerRefresh() end
end

local function clicked(id)
    return self:pressed("ui.click:" .. id)
end

local worn = {}

local function equip(slot, index)
    local group = view.outfits[slot]
    if group.parameter then
        self:find(group.node):set_animation_parameter(group.parameter, "int", index)
    else
        for i, id in ipairs(group.nodes) do
            self:find(id):set("azure.renderable", "visible", i == index)
        end
    end
    worn[slot] = index
    for _, menu in ipairs(view.menus) do
        for _, item in ipairs(menu.items) do
            if item.op == "equip" and item.value.slot == slot then
                self:ui_class(item.id, "selected", item.value.index == index)
            end
        end
    end
end

function shutdown()
    if open and open.form=="timerPresets" then timerClose(true) end
    if view.journal and Account.profile then Desk.stop() end
    if view.account then Account.stop() end
end

local function showMenu(nextMenu)
    if open then
        if open.form=="timerPresets" and not timerClose(false) then return false end
        if view.journal and not Desk.close() then return false end
        self:ui_visible(open.id, false)
        for _,id in ipairs(open.cover or {}) do self:ui_class(id,"modal-covered",false) end
        if open.edit then
            self:ui_visible(open.edit, false)
            self:ui_visible(open.summary, true)
        end
    end
    if view.mixer and (open or nextMenu) then Account.audio.cue(nextMenu and "click" or "cancel") end
    open = nextMenu
    if view.actor then self:ui_visible(view.actor.trigger,not open) end
    if view.guide and open then Dialogue.guide(false) end
    if open then
        for _,id in ipairs(open.cover or {}) do self:ui_class(id,"modal-covered",true) end
        self:ui_visible(open.id, true)
        if view.journal and Desk.handles(open.id) then Desk.panel(open)
        elseif open.panel then panelOpen(open) end
        if open.form then Account[open.form](open) end
        if open.edit then
            self:ui_visible(open.edit, true)
            self:ui_visible(open.summary, false)
        end
    end
    return true
end

local function lightingSelection(index)
    for _, menu in ipairs(view.menus) do
        for _, item in ipairs(menu.items) do
            if item.op == "lighting" then
                self:ui_class(item.id, "selected", view.lighting.targets[item.value].index == index)
            end
        end
    end
end

local function changeLighting(name)
    local target = view.lighting.targets[name]
    local control = self:find(view.lighting.selector)
    if view.scenery then
        local ok,locked=Account.scenery.period(name)
        if ok then showMenu(nil)
        elseif open then Inventory.restricted(open,locked) end
        return
    end
    if not showMenu(nil) then return end
    if view.account and not Account.profile.preference("presentation/light",name) then return end
    if control then
        control:set("azure.lighting-selector", "index", target.index)
        lightingSelection(target.index)
    else
        self:load_level(target.level)
    end
end

local function statusChoice(index)
    for id, asset in pairs(view.imageSets.choices[index]) do self:ui_image(id, asset) end
    for _, menu in ipairs(view.menus) do
        for _, item in ipairs(menu.items) do
            if item.op == "look" then self:ui_class(item.id, "selected", item.value == index) end
        end
    end
end

local function selectItem(item)
    if item.op == "lighting" then
        changeLighting(item.value)
    elseif open.form then
        Account[open.form](open, item)
    elseif view.journal and Desk.handles(open.id) then
        Desk.panel(open, item)
    elseif open.panel then
        panelItem(open, item)
    elseif item.op == "look" then
        statusChoice(item.value)
    elseif item.op == "menu" then
        for _, menu in ipairs(view.menus) do
            if menu.id == item.value then showMenu(menu) break end
        end
    elseif item.op == "close" then
        showMenu(nil)
    elseif item.op == "exit" then
        if view.actor then
            showMenu(nil)
            if view.novel and Dialogue.disconnected() then
                if curtain then curtain.leave() else self:request_player_exit() end
                return
            end
            if view.novel then Dialogue.signal("exit") end
            Account.actor.finish()
        else self:request_player_exit() end
    elseif item.op == "toggle" then
        item.hidden = not item.hidden
        self:ui_visible(item.value, not item.hidden)
        self:ui_class(item.id, "selected", not item.hidden)
    elseif item.op == "locale" then
        changeLanguage(item.value)
    elseif item.op == "equip" then
        equip(item.value.slot, item.value.index)
    elseif item.op == "prop" then
        local source = assert(self:find(item.value.node))
        local visible = not source:get("azure.renderable", "visible")
        source:set("azure.renderable", "visible", visible)
        self:ui_class(item.id, "selected", visible)
    elseif item.op == "track" or item.op == "page" then
        playlistItem(item)
    elseif item.op == "preset" then
        timerPreset(item.value)
    elseif item.op == "chime" then
        if not view.preferences or Account.set("chime",item.value) then timerSound(item.value, true) end
    end
end

local initialized = false
function update(dt)
    if not initialized then
        if view.account then Account.start(changeLanguage, function() clock(true) end) end
        if not view.preferences then changeLanguage(locale) end
        if view.journal then Desk.start() end
        if view.timers and view.timers.storage then timerSetup(view.switches,showMenu) end
        if view.mixer then
            Account.audio = Mixer.open(view.mixer, datasets.master, Account.profile,
                function(id) return self:find(id) end, Account.setting)
            Account.mix = Account.audio.bus
        end
        if view.equipment then
            Account.gear=Equipment.bind(view.equipment,datasets.master,Account.profile,
                function(id) return self:find(id) end)
        end
        if view.actor then
            Account.actor=Actor.open(view.actor,function(id) return self:find(id) end,Account.gear,Account.audio)
        end
        if view.novel then Dialogue.init(showMenu) end
        if view.actor and view.actor.cycle then
            Account.actor.activities(view.novel and Dialogue.voicing)
        end
        if view.actor and view.actor.departures then
            Account.actor.departures(datasets.master.departures,view.equipment.props,Account.profile,
                function() return timerInteraction(),not open and not arrival end,
                Dialogue.voicing,function(id) return Dialogue.signal("departure",id) end,
                function() return tonumber(self:local_datetime():sub(9,10)) end)
        end
        for slot, group in pairs(view.outfits or {}) do equip(slot, group.initial) end
        for _, menu in ipairs(view.menus) do
            for _, item in ipairs(menu.items) do
                if item.op == "prop" then self:ui_class(item.id, "selected", item.value.visible) end
            end
        end
        if view.music then playlistInit() end
        if view.imageSets then statusChoice(view.imageSets.initial) end
        if view.timers then timerSound(view.account and Account.setting("chime",1) or 1, false) end
        if view.scenery then
            Account.scenery=Scenery.open(view,datasets.master,Account.profile,Account.audio,
                function(id) return self:find(id) end,lightingSelection)
        elseif view.lighting then
            local control = self:find(view.lighting.selector)
            if control then
                local saved = view.account and Account.profile.get("presentation/light")
                local target = saved and view.lighting.targets[saved]
                if target then control:set("azure.lighting-selector", "index", target.index) end
                lightingSelection(control:get("azure.lighting-selector", "index"))
            end
        end
        if datasets.flow then
            curtain=SceneFlow.room(self,datasets.flow,Account.profile)
            arrival=true
        end
        initialized = true
    end
    if view.mixer and Account.audio.advance then Account.audio.advance(dt) end
    clock()
    if curtain then
        if curtain.step(dt) then return end
        if arrival then
            arrival=false
            if view.novel then Dialogue.arrive()
            elseif view.actor then Account.actor.greet() end
        end
    end
    if view.scenery then Account.scenery.step(dt) end
    if view.actor and view.equipment and Account.gear.idle and (not view.novel or not Dialogue.active()) then
        Account.gear.idle(dt,Account.actor.ease,Account.actor.phase()=="invite")
    end
    local idle=not open and (not view.timers or timerInteraction()=="tap")
    if view.novel and Dialogue.step(dt,clicked,self:pressed("ui.close"),idle) then
        if view.music then playlistOpeningStep() end
        Account.actor.step(dt,timerPhase(),false)
        return
    end
    if view.music then playlistStep(clicked) end
    if view.timers then timerStep(dt, clicked, showMenu) end
    if view.actor then
        local away=Account.actor.away and Account.actor.away()
        local tap=not open and not away and clicked(view.actor.trigger)
        if tap and Account.actor.touch and Account.actor.touch() then tap=false end
        if tap and view.novel then
            local reaction=timerInteraction()
            if Dialogue.interact(reaction) then return end
            if Dialogue.disconnected() then tap=false end
        end
        local safe=not (Account.actor.protected and Account.actor.protected())
        local invite=view.novel and not tap and not away and safe and Dialogue.invitation(timerInteraction())
        if Account.actor.step(dt,timerPhase(),tap,invite) then
            if curtain then curtain.leave() else self:request_player_exit() end
            return
        end
        if view.novel then
            Dialogue.guide(invite and not open,dt)
            Dialogue.ambient(dt,timerPhase(),not open and not tap and not invite)
        end
        local role=Account.actor.phase()
        if role~=inputRole then
            self:ui_class(view.actor.trigger,"work",role=="work")
            if view.actor.phases and view.actor.phases.invite then self:ui_class(view.actor.trigger,"invite",role=="invite") end
            inputRole=role
        end
    end
    if view.journal then Desk.step() end
    if view.panels then panelStep(clicked, showMenu, open) end
    if self:pressed("ui.close") then showMenu(nil) end
    for _, switch in ipairs(view.switches) do
        if clicked(switch.trigger) then
            if not showMenu(nil) then return end
            if switch.timerMode~=nil then timerSwitch(switch) return end
            if view.timers and not timerReset() then return end
            for _, id in ipairs(switch.hide) do self:ui_visible(id, false) end
            for _, id in ipairs(switch.show) do self:ui_visible(id, true) end
        end
    end
    for _, menu in ipairs(view.menus) do
        if clicked(menu.trigger) or (menu.alternate and clicked(menu.alternate)) then
            if open == menu then showMenu(nil) else showMenu(menu) end
            break
        end
    end
    if open then
        for _, item in ipairs(open.items) do
            if clicked(item.id) then selectItem(item) break end
        end
    end
    if view.timers and view.timers.storage then timerEditing(clicked) end
end

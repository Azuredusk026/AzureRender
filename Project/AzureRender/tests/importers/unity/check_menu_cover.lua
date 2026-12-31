-- Opening one form must not reset the user's own visibility choice.
datasets={canvas={labels={},switches={},menus={
    {id="one",trigger="first",cover={"clock","profile"},items={}},
    {id="two",trigger="second",cover={"clock"},items={}}
}}}
local visibility,covered,pressed={profile=false},{},nil
self={}
function self:pressed(name) return name==pressed end
function self:ui_class(id,name,state) assert(name=="modal-covered") covered[id]=state end
function self:ui_visible(id,state) visibility[id]=state end
dofile("assets_public/importers/unity/runtime/unity_controls.lua")
local function click(id)
    pressed=id
    update(.1)
end
click("ui.click:first")
assert(covered.clock and covered.profile and visibility.one)
click("ui.click:second")
assert(covered.clock and not covered.profile and not visibility.one and visibility.two)
click("ui.close")
assert(not covered.clock and not visibility.two and not visibility.profile)

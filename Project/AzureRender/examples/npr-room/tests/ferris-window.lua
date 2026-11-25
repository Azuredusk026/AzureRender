local saved = {["work-calendar"]={2,{}, {1,0,999}}}
local visible, pressed, model = {}, "", false
local host = {find=function() return {set=function(_,_,_,v) model=v end} end,
    pressed=function(_,k) return k==pressed end, ui_visible=function(_,k,v) visible[k]=v end,
    ui_text=function() end, read_save=function(_,k) return saved[k] end,
    try_write_save=function(_,k,v) saved[k]=v; return true end, local_datetime=function() return "20261125120000" end}
local function create()
    return new_ferris_window(host,{FerrisWheel={1000,""}},{"wheel"},1)
end
local wheel=create()
local function click(key) pressed=key; wheel:update() end
click("ferris-window")
assert(not visible["ferris-buy"] and not model and not saved["room-purchases"])
saved["work-calendar"][3][3]=1000
click("ferris-window"); assert(visible["ferris-buy"])
click("ferris-buy"); assert(model and saved["room-purchases"][2][1][2]==1000)
wheel=create(); assert(model)
click("ferris-window"); assert(not model and saved["room-windows"][2][1][2]==false)
wheel=create(); assert(not model and #saved["room-purchases"][2]==1)

local earned = {2, {}, {12, 0, 13999}, 0}
local grants, ledger, writes, reject = nil, nil, 0, false
local host = {}

function host:read_save(slot)
    if slot == "work-calendar" then return earned end
    if slot == "room-unlocks" then return grants end
    assert(slot == "room-purchases")
    return ledger
end
function host:try_write_save(slot, value)
    assert(slot == "room-purchases")
    writes = writes + 1
    if reject then return false end
    ledger = value
    return true
end
function host:local_datetime() return "20261117110000" end

local catalog = {City = {14000, ""}, Horizon = {6000, ""}, Expired = {1, "20261001235959"}}
local wallet = new_room_wallet(host, catalog)
assert(wallet:balance() == 13999)
assert(select(2, wallet:purchase("City")) == "insufficient" and writes == 0 and not ledger)
assert(select(2, wallet:purchase("Expired")) == "unavailable" and writes == 0)
assert(select(2, wallet:purchase("Missing")) == "unavailable" and writes == 0)
earned[3][3] = 14000
reject = true
assert(select(2, wallet:purchase("City")) == "save-failed" and writes == 1 and not ledger)
assert(wallet:balance() == 14000 and not wallet:owns("City"))
reject = false
assert(wallet:purchase("City") and wallet:owns("City") and wallet:balance() == 0)
assert(ledger[2][1][1] == "City" and ledger[2][1][2] == 14000 and #ledger[2] == 1)
assert(not wallet:purchase("City") and writes == 2)
local reopened = new_room_wallet(host, catalog)
assert(reopened:owns("City") and reopened:balance() == 0)
earned[3][3] = 20000
grants = {1, {}, {"Horizon"}}
assert(select(2, reopened:purchase("Horizon")) == "owned" and writes == 2)
assert(reopened:balance() == 6000)
ledger = {2, {{"City", 14000}}}
assert(select(2, reopened:purchase("Horizon")) == "save-failed" and writes == 2)

local records, blocked, now, grantWrites = {}, {}, "20251224235959", 0
local store = {}
function store:read_save(name) return records[name] end
function store:local_datetime() return now end
function store:try_write_save(name, value)
    if blocked[name] then return false end
    records[name] = value
    if name == "room-first-points" then grantWrites = grantWrites + 1 end
    return true
end
local firstPoints = new_room_first_points(store, "20251225000000", 10000)
assert(firstPoints:ensure() and firstPoints:credit() == 0 and grantWrites == 0)
now = "20251225000000"
blocked["room-first-points"] = true
assert(not firstPoints:ensure() and firstPoints:credit() == 0)
blocked["room-first-points"] = false
assert(firstPoints:ensure() and firstPoints:credit() == 10000 and grantWrites == 1)
local later = new_room_first_points(store, "20251225000000", 10000)
assert(later:ensure() and later:credit() == 10000 and grantWrites == 1)
records["room-first-points"] = {2, 20000}
assert(later:ensure() and later:credit() == 0 and records["room-first-points"][1] == 2)

records["work-calendar"] = {2, {}, {1, 0, 2999.0}, 0}
local cupCatalog = {Cup_2A = {3000, ""}}
local cups = new_room_wallet(store, cupCatalog, function() return later:credit() end)
assert(math.type(cups:balance()) == "integer")
assert(select(2, cups:purchase("Cup_2A")) == "insufficient")
records["work-calendar"][3][3] = 3000
blocked["room-purchases"] = true
assert(select(2, cups:purchase("Cup_2A")) == "save-failed" and cups:balance() == 3000)
blocked["room-purchases"] = false
assert(cups:purchase("Cup_2A") and cups:balance() == 0)
assert(select(2, cups:purchase("Cup_2A")) == "owned" and #records["room-purchases"][2] == 1)

-- The picture activity extends the existing calendar. Switching activity mode
-- must not hide earned points or re-credit an existing purchase.
local v3 = {3, {{"2026", {{"1211", 170}}}}, {9, 20, 17100}, 5, false, {1, true, 865}}
records["work-calendar"] = v3
local combined = {Cup_2A={3000,""}, City={14000,""}, Horizon={6000,""}}
local shop = new_room_wallet(store, combined)
assert(shop:balance() == 14100 and shop:purchase("City") and shop:balance() == 100)
v3[6] = {1, false, 1800}
assert(new_room_wallet(store, combined):balance() == 100)
assert(records["work-calendar"] == v3 and v3[3][3] == 17100 and #records["room-purchases"][2] == 2)
for _,bad in ipairs({
    {4, {}, {2, 0, 53000}, 0, false, {1,false,0}},
    {3, {}, {2, 0, 53000}, 0, true},
    {3, {}, {2, 0, 53000}, 0, false, {2,false,0}},
    {3, {}, {2, 0, 53000}, 0, false, {1,false,1801}},
    {3, {}, {2, 0, 53000}, 0, false, {1,2,111}},
    {3, {}, {2, 0, "53000"}, 0, false, {1,false,0}},
    {2, {}, {2, 0, 53000.25}, 0}
}) do
    records["work-calendar"] = bad
    assert(shop:balance() == 0 and select(2,shop:purchase("Horizon")) == "insufficient")
    assert(records["work-calendar"] == bad and #records["room-purchases"][2] == 2)
end

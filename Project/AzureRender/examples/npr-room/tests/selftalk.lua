local config = {min=30,max=160,reset=60,probability=75,limit=4}
local luck, integer = 0, 1
local function random(n) return n and math.min(n,integer) or luck end
local clock = new_self_talk_clock(config, random)
local function take(stamp, ready)
    local bank, episode = clock:take(stamp, true, ready ~= false)
    return bank and bank .. tostring(episode or "")
end
assert(not take("20261125070000"))
assert(not take("20261125070059"))
assert(not take("20261125070100", false))
assert(take("20261125070100") == "clock1")
assert(take("20261125070131") == "regular")
assert(take("20261125122900") == "clock2")
assert(take("20261125173000") == "regular")
assert(not take("20261126000000"))
clock:take("20261125235959", false, true)
assert(not take("20261126000000"))
assert(take("20261126000100") == "clock4")
assert(take("20261126000130") == "clock5")
assert(take("20261126000200") == "regular")
clock:work(7199.1)
clock:work(0)
assert(take("20261126000230") == "worked1")
clock:take("20261126000231", false, true)
assert(not take("20261126000300"))
integer=100
assert(not take("20261126000400"))
integer=1
assert(take("20261126000401") == "regular")
clock:restart("20261126000410")
assert(not take("20261126000439"))
assert(take("20261126000440") == "regular")

-- Midnight episodes share a rotation across dates even if only one ran the previous day.
local midnight = new_self_talk_clock(config, random)
local function firstOfDay(day)
    midnight:take(day .. "000000", false, true)
    assert(not midnight:take(day .. "000000", true, true))
    local bank, episode = midnight:take(day .. "000100", true, true)
    assert(bank == "clock")
    return episode
end
assert(firstOfDay("20261127") == 4)
assert(firstOfDay("20261128") == 5)

local function afterWork(hours, day, worked)
    local stamp = day .. "090000"
    worked:take(stamp, false, true)
    worked:work(3600 * hours)
    worked:work(0)
    assert(not worked:take(stamp, true, true))
    return worked:take(day .. "090100", true, true)
end
local worked = new_self_talk_clock(config, random)
local bank, episode = afterWork(5, "20261201", worked)
assert(bank == "worked" and episode == 2)
bank, episode = afterWork(5, "20261202", worked)
assert(bank == "worked" and episode == 3)
bank, episode = afterWork(0, "20261203", worked)
assert(bank == "worked" and episode == 4)
assert(afterWork(5, "20261204", worked) == "regular")

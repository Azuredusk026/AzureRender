local rng = function(low, high) return high == 5 and 5 or low end
local started = {}
local function host()
    return {find = function(_, id)
        return {audio_playing = function() return false end,
                try_audio_play = function() started[#started + 1] = id; return true end}
    end}
end
local config = {
    capacity = 5, meltSeconds = 10, coldChance = 30,
    actions = {Drink = "drink", Pour = "hot"},
    cues = {Single = {"ice"}, Double = {"first", "second"}},
}
local cold = new_room_drink_callbacks(host(), config, rng)
local outcome, detail = cold.dispatch({"Double"})
assert(outcome == "ice-audio-start-queued" and detail == "first")
cold.dispatch({"Double"})
cold.dispatch({"Double"})
assert(table.concat(started, ",") == "first,second,first")
local change, amounts = cold.dispatch({"Drink"})
assert(change == "drink-state-changed" and amounts[1] == 5 and amounts[2] == 4 and amounts[3])
assert(cold.dispatch({"Pour"}) == "drink-state-unchanged")
cold.tick(10)
assert(cold.dispatch({"Single"}) == "ice-audio-inactive")
for _ = 1, 4 do cold.dispatch({"Drink"}) end
local refill, state = cold.dispatch({"Pour"})
assert(refill == "drink-state-changed" and state[1] == 0 and state[2] == 5 and not state[3])
assert(cold.dispatch({"Single"}) == "ice-audio-inactive")
assert(cold.dispatch({"Unregistered"}) == nil)
local empty = new_room_drink_callbacks(host(), config, function(low) return low end)
assert(empty.dispatch({"Drink"}) == "drink-state-unchanged")

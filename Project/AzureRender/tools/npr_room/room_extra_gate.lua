-- The shop and the story player run in separate script environments.
-- Reuse the ledger reader, including its rejection of inconsistent prices.
local function new_room_extra_gate(host, chapters, authored)
    if chapters ~= room_story_chapters then return nil end
    local wallet = new_room_wallet(host, datasets.chapters.prices)
    local gate = {log={table.unpack(chapters)}}
    for _, chapter in ipairs(datasets.chapters.extra) do
        assert(not authored[chapter.group])
        authored[chapter.group] = chapter
        gate.log[#gate.log + 1] = chapter
    end

    function gate:owns(chapter)
        return wallet:refresh() and wallet:bought(chapter.purchase)
    end

    function gate:next(played)
        if wallet:refresh() then
            for _, candidate in ipairs(datasets.chapters.extra) do
                if not played[candidate.group] and wallet:bought(candidate.purchase) then
                    return candidate
                end
            end
        end
    end
    return gate
end

-- Bind only private dataset rows. Both controllers consume the same indexed
-- voice tuple; a timed line additionally carries its source event number.
local self_talk_config = datasets.responses.selfTalk
do
    local function bind(rows)
        for _, row in ipairs(rows) do
            if row.bodyMotion then
                row[1], row[2], row[3] = row.asset, row.text, row.seconds
            else
                row.faceMotion, row.moveMouth = row[6], row[7]
            end
        end
    end
    bind(responses)
    for _, rows in pairs(self_talk_config.banks) do bind(rows) end
end

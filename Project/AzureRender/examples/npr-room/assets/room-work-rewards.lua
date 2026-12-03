local mainGroups = {}
for episode = 1, 31 do
    mainGroups[episode] = string.format("main_%02d", episode)
end

work_reward_config = {
    exp = {minutes = 1, perBlock = 10, maxHours = 12},
    points = {minutes = 1, perBlock = 10, maxHours = 12},
    levelThresholds = {
        1, 250, 350, 380, 430, 450, 550, 550, 580, 590, 600, 550,
        800, 300, 800, 700, 900, 900, 900, 900, 900, 750, 850, 900,
        900, 950, 1100, 1200, 1500, 1800, 500, 750, 2000, 2100, 2200, 2500, 2800,
    },
    fallbackThreshold = 3000,
    readMainEpisode = function()
        return completed_room_main_episode(self, mainGroups)
    end,
}

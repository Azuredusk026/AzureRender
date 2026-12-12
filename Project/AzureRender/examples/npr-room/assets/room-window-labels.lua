-- Display names are separate from the catalogue identifiers used in saves and purchases.
local roomLocale = 3
local roomNames = {
    Fireworks = {"烟火", "煙火"}, DeepSea = {"深海"}, Books = {"书页", "書頁"},
    WindBell = {"风铃", "風鈴"}, Sakura = {"樱花", "櫻花"}, Snow = {"飘雪", "飄雪"},
    LightRain = {"小雨"}, HeavyRain = {"大雨"}, ThunderRain = {"雷雨"}, Jet = {"航迹", "航跡"},
    Balloon = {"气球", "氣球"}, Day = {"白天"}, Sunset = {"黄昏", "黃昏"}, Night = {"夜晚"},
    Cloudy = {"多云", "多雲"}, Whale = {"鲸鸣", "鯨鳴"}, HotSpring = {"温泉", "溫泉"},
    Space = {"星空"}, Locomotive = {"列车", "列車"}, BlueButterfly = {"蓝蝶", "藍蝶"},
    City = {"城市"}, Jellyfish = {"水母"}, ValentineSweets = {"情人节甜点", "情人節甜點"},
    Aurora = {"极光", "極光"}, Tulip = {"郁金香", "鬱金香"}, FerrisWheel = {"摩天轮", "摩天輪"},
    FreshGreenery = {"新绿", "新綠"}, SpaceB = {"星河"}, Horizon = {"地平线", "地平線"},
    RadioNoise = {"电台杂音", "電台雜音"}, PinkNoise = {"粉红噪声", "粉紅噪聲"},
    RecordNoise = {"唱片底噪"}, Wind = {"风声", "風聲"}, CookSimmer = {"炖煮", "燉煮"},
    Crickets = {"蟋蟀"}, Frog1 = {"蛙鸣一", "蛙鳴一"}, Frog2 = {"蛙鸣二", "蛙鳴二"},
    Chicada = {"蝉鸣", "蟬鳴"}, Higurashi = {"暮蝉", "暮蟬"}, TurtleDove = {"斑鸠", "斑鳩"},
    BirdChorus = {"鸟鸣", "鳥鳴"}, Sea = {"海浪"}, RoomNoise = {"室内底噪", "室內底噪"},
    CookTypeB = {"烹饪", "烹飪"}, Fireplace = {"壁炉", "壁爐"}, Brook = {"溪流"},
    Locked = {"未解锁", "未解鎖"}, Enable = {"开启", "開啟"}, Mute = {"静音", "靜音"},
    Windowview = {"切换窗景", "切換窗景"}, Points = {"积分", "積分"},
    Story = {"剧情解锁", "劇情解鎖"}, Purchase = {"需购买", "需購買"},
    Notenoughpoints = {"积分不足", "積分不足"},
}
local function sceneName(name)
    if roomLocale == 3 or roomLocale == 4 then
        local key = name:gsub(" ", "")
        local words = roomNames[key]
        if words then return words[roomLocale - 2] or words[1] end
    end
    return name
end
local function accessHint(hint, rule)
    if not hint or (roomLocale ~= 3 and roomLocale ~= 4) then return hint end
    if rule[1] == "purchase" then
        return sceneName("Purchase") .. " · " .. rule[2] .. " " .. sceneName("Points")
    end
    return sceneName("Story")
end

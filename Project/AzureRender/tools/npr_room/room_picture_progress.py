"""Install the optional second bookshelf story without modifying the source save."""

from copy import deepcopy
import uuid

from .room_desk_book import GROUP, replace_once
from .room_parity_audit import require
from .room_picture_story import KEY, MUSIC
from .story_chapters import lua_value

LAST = "special_bearsrestaurant_scenario_002"
SECOND = "picture-book-ending"
MODE = "picture-book-activity"


def validate_ending(chapter, media, catalog, playback):
    commands = chapter["commands"]
    require(chapter["group"] == LAST and chapter["category"] == 51 and chapter["episode"] == 2
            and [row["row"] for row in commands] == list(range(2074, 2095)), "Unexpected ending program")
    events = [(row["row"], row["command"], row["arguments"]) for row in commands if row["command"] != "Text"]
    require(events == [
        (2074, "ChangeWindowView", ["Night", "1", "0", "0"]),
        (2075, "PlayBGM", [MUSIC[0], "0.7", "0", "0"]),
        (2076, "ChangeLayout", ["BearsRestaurantMugCup_1", "1", "0", "0"]),
        (2080, "ChangeMotion", ["0", "2", "0", "0"]),
        (2081, "ChangeMotion", ["0", "1", "0", "0"]),
    ], "Unsupported ending cue")
    voices = [row for row in commands if row["command"] == "Text"]
    require(len(media) == len(voices) == 16 and len(chapter["subtitle"]) == 7
            and {row["audioGuid"] for row in voices} == {item["guid"] for item in media}
            and all(set(row["translations"]) == set(chapter["subtitle"]) for row in voices),
            "Expected sixteen localized voices")
    clips = {}
    for item in media:
        guid = item["guid"]
        path = "voice/" + str(uuid.UUID(guid)) + ".ogg"
        source = catalog[guid]
        digest = source["sha256"]
        native = playback[digest + ".ogg"]
        require(path == item["asset"] and path not in clips and source["media"] == "media/" + digest + ".ogg"
                and native["sampleRate"] == 48000 and native["channels"] in (1, 2) and native["frames"] > 0,
                "Invalid ending voice")
        clips[path] = digest
    return clips


# Version 3 is written only when the player selects this activity. Older clients already
# reject newer formats. A daily edit, a point reward and an activity settlement share a write.
READER = '''local workCalendar, room_main_groups
local function pictureRoster(host)
    local document = host:read_save("room-unlocks")
    if type(document) ~= "table" or document[1] ~= 1 or type(document[2]) ~= "table" then return end
    local seen, count = {}, 0
    for _, group in ipairs(document[2]) do
        if type(group) ~= "string" or group == "" or seen[group] then return end
        if group == "special_bearsrestaurant_scenario_002" and not seen["special_bearsrestaurant_scenario_001"] then return end
        seen[group] = true
        if group == room_main_groups[count + 1] then count = count + 1 end
    end
    if count >= 10 then return seen end
end

local function readActivity(value)
    if type(value) ~= "table" or value[1] ~= 3 then return end
    local a = value[6]
    if #value ~= 6 or type(value[5]) ~= "boolean" or type(a) ~= "table" or #a ~= 3 or a[1] ~= 1
        or type(a[2]) ~= "boolean" or type(a[3]) ~= "number" or not (a[3] >= 0 and a[3] <= 1800) then return end
    return a
end'''

# The mode expires as soon as the ending is durably recorded, even after a crash.
# Toggle and settlement both read the old document immediately before each write.
PUBLISH = '''        local current, writable, earned, active, completed, prior = readWorkDays(rewards)
        if not writable then return false end
        local engaged, xp = false, 0
        if prior then
            local roster = pictureRoster(runtime)
            if not roster then return false end
            engaged = prior[2] and not roster["special_bearsrestaurant_scenario_002"]
            xp = prior[3]
        end
        if switch ~= nil then
            local roster = pictureRoster(runtime)
            if not roster or roster["special_bearsrestaurant_scenario_002"] or active > 0 or pendingActive > 0
                or #pendingSettlements > 0 or pendingCompletion or recoverPending then return false end
            if switch == engaged then return true end
            engaged = switch
        end'''

SETTLE = '''            for _, event in ipairs(pendingSettlements) do
                local seconds = active + event[1]
                if engaged and not event[2] then
                    xp = math.min(1800, xp + linearReward(seconds, rewards.exp))
                    if xp >= 1800 - 1e-7 then xp = 1800 end
                    earned = {earned[1], earned[2], earned[3] + math.floor(linearReward(seconds, rewards.points) + 1e-7)}
                else
                    local episode = rewards.readMainEpisode and rewards.readMainEpisode() or 0
                    earned = settle_work_reward(rewards, earned, seconds, episode)
                end
                active = 0
            end'''

COMMIT = '''        local activityAfter
        if prior or switch ~= nil then
            activityAfter = {1, engaged, xp}
            document[1], document[5], document[6] = 3, completed == true, activityAfter
        end
        if not runtime:try_write_save(workSlot, document) then return false end
        activity = activityAfter'''

API = '''    function calendar:pictureMode()
        return activity ~= nil and activity[2], activity and activity[3] or 0
    end

    function calendar:setPictureMode(enabled)
        return type(enabled) == "boolean" and rewards ~= nil and publish(nil, nil, enabled)
    end

    function calendar:pictureFinished()
        if activity then activity = {1, false, activity[3]} end
    end

    if activity then
        local roster = pictureRoster(runtime)
        if not roster or roster["special_bearsrestaurant_scenario_002"] then calendar:pictureFinished() end
    end'''


def mount_rewards(script):
    """Keep the calendar slot and normal version-1/2 path intact until opt-in."""
    def sub(old, new):
        nonlocal script
        script = replace_once(script, old, new)

    sub("local workCalendar\n", "")
    sub("local room_main_groups = ", "room_main_groups = ")
    anchor = "local function readWorkDays(rewards)"
    sub(anchor, READER + "\n\n" + anchor)
    start = script.index(anchor)
    end = script.index("local function encodeWorkDays", start)
    reader = script[start:end]
    secure = replace_once(reader, "rewards and 2 or 1", "rewards and 3 or 1")
    secure = replace_once(secure, "    if (value[1] ~= 1 and value[1] ~= 2)",
                          "    local activity = readActivity(value)\n"
                          "    local legacy = value[1] ~= 3\n"
                          "    if not legacy and not activity then return result, false, initial, 0 end\n"
                          "    if (value[1] ~= 1 and value[1] ~= 2 and not activity)")
    secure = secure.replace("return {}, true, initial", "return {}, legacy, initial")
    secure = secure.replace("return result, true, initial, 0 end\n    for _, year",
                            "return result, legacy, initial, 0 end\n    for _, year")
    secure = replace_once(secure, "if value[1] == 2 and", "if (value[1] == 2 or activity) and")
    secure = replace_once(secure, "active, value[5] == true", "active, value[5] == true, activity")
    secure = replace_once(secure, "return result, true, initial, 0, value[1]", "return result, legacy, initial, 0, value[1]")
    sub(reader, secure)
    sub("progression, interrupted, completedTimer = readWorkDays", "progression, interrupted, completedTimer, activity = readWorkDays")
    sub("function publish(editedDate, seconds)\n        if not editedDate",
        "function publish(editedDate, seconds, switch)\n        if switch == nil and not editedDate")
    sub("        local current, writable, earned, active, completed = readWorkDays(rewards)\n"
        "        if not writable then return false end", PUBLISH)
    begin = script.index("            for _, completed in ipairs(pendingSettlements) do")
    finish = script.index("            document = {2, days", begin)
    sub(script[begin:finish], SETTLE + "\n")
    sub("        if not runtime:try_write_save(workSlot, document) then return false end", COMMIT)
    sub("function calendar:settle(recordCompletion)", "function calendar:settle(recordCompletion, recovered)")
    sub("pendingSettlements[#pendingSettlements + 1] = pendingActive",
        "pendingSettlements[#pendingSettlements + 1] = {pendingActive, recovered == true}")
    sub("recoverPending = false\n            self:settle()", "recoverPending = false\n            self:settle(false, true)")
    sub("    function calendar:progressFraction()", API + "\n\n    function calendar:progressFraction()")
    return script


def compact_chapter(chapter):
    """Share just the field names of dialogue rows, keeping each value literal."""
    texts = [c for c in chapter["commands"] if c["command"] == "Text"]
    keys = tuple(texts[0])
    require(len(keys) < 70 and all(set(t) == set(keys) for t in texts), "Inconsistent dialogue schema")
    args = [f"p{i}" for i in range(len(keys))]
    fields = ",".join("[" + lua_value(k) + "]=" + p for k, p in zip(keys, args))
    constructor = "local function line(" + ",".join(args) + ") return {" + fields + "} end "
    commands = [lua_value(c) if c["command"] != "Text" else
                "line(" + ",".join(lua_value(c[key]) for key in keys) + ")" for c in chapter["commands"]]
    header = lua_value({k: v for k, v in chapter.items() if k != "commands"})[:-1]
    return "(function() " + constructor + "return " + header + ",commands={" + ",".join(commands) + "}} end)()"


STATUS = '''local function pictureStoryReady(host, chapter, replay)
    local seen = pictureRoster(host)
    if not seen then return false end
    if chapter == pictureEnding then
        if not seen[pictureStory.group] then return false end
        if not seen[pictureEnding.group] then
            if not workCalendar then return false end
            local enabled, xp = workCalendar:pictureMode()
            if not enabled or xp < 1800 then return false end
        end
    end
    return (seen[chapter.group] == true) == (replay == true)
end'''

# Do not refresh the roster on every frame. The existing menu refreshes on a change
# of language/availability, on exit from a story and after a mode selection.
MENU = '''        if chapters == room_story_chapters then
            local seen = available and pictureRoster(host)
            local finished = seen and seen[pictureEnding.group]
            local enabled, xp = false, 0
            if workCalendar then enabled, xp = workCalendar:pictureMode() end
            local lang = currentLanguage()
            local offer = seen and not finished and workCalendar ~= nil
            local canEnd = seen and (finished or seen[pictureStory.group] and enabled and xp >= 1800)
            host:ui_visible("picture-book-activity", offer == true)
            host:ui_visible("picture-book-story", not not seen)
            host:ui_visible("picture-book-ending", canEnd == true)
            if seen then
                host:ui_text("picture-book-story", "1  " .. pictureStory.title[lang] .. "  " .. pictureStory.subtitle[lang])
                if offer then
                    local toggle = {Ja="切替", En="Switch", ZhHans="切换", ZhHant="切換", Pt="Alternar", Ko="전환", Ru="Сменить"}
                    local status = enabled and "✓ " or "○ "
                    host:ui_text("picture-book-activity", status .. pictureStory.title[lang] .. "  " ..
                        tostring(math.floor(xp)) .. "/1800  ·  " .. toggle[lang])
                end
                if canEnd then host:ui_text("picture-book-ending", "2  " .. pictureEnding.subtitle[lang]) end
            end
        end'''

SELECT = '''            if chapters == room_story_chapters and host:pressed("picture-book-activity") then
                if workCalendar then
                    local enabled = workCalendar:pictureMode()
                    workCalendar:setPictureMode(not enabled)
                    refreshMenu(level, available)
                end
            elseif chapters == room_story_chapters and
                    (host:pressed("picture-book-story") or host:pressed("picture-book-ending")) then
                local choice = host:pressed("picture-book-ending") and pictureEnding or pictureStory
                story:start(choice, level, progress:canStart(choice, level, true), true)
            elseif host:pressed(prefix .. "start") then'''

STYLE = """
#picture-book-activity, #picture-book-ending { width: 34vh; margin-top: .6vh; padding: .6vh;
    text-align: left; white-space: normal; background-color: #3c304d; color: #ffedcf; tab-index: auto; }
#picture-book-activity:hover, #picture-book-activity:focus, #picture-book-ending:hover, #picture-book-ending:focus {
    background-color: #775881; }
"""


def mount_ending(entry, document, script, first, ending):
    require(first["group"] == GROUP and ending["group"] == LAST and KEY in entry["runtime"]["input"],
            "Install the first episode before the ending")
    project = deepcopy(entry)
    button = '<button id="{0}" data-action="{0}" style="display: none;"></button>'
    for key in (SECOND, MODE):
        require(key not in document and key not in project["runtime"]["input"] and key not in script, "Duplicate ending")
        project["runtime"]["input"][key] = []
        document = replace_once(document, button.format(KEY), button.format(KEY) + button.format(key))
    document = replace_once(document, "#picture-book-category {", STYLE + "#picture-book-category {")
    script = mount_rewards(script)

    def sub(old, new):
        nonlocal script
        script = replace_once(script, old, new)

    def block(before, after, value):
        start = script.index(before)
        stop = script.index(after, start)
        sub(script[start:stop], value)

    sub("local pictureStory = " + lua_value(first),
        "local pictureStory = " + compact_chapter(first) + "\nlocal pictureEnding = " + compact_chapter(ending))
    block("local function pictureStoryReady(host)", "\n\nlocal function pictureStoryState", STATUS)
    sub("authored[pictureStory.group] = pictureStory end",
        "authored[pictureStory.group], authored[pictureEnding.group] = pictureStory, pictureEnding end")
    block("        if chapter == pictureStory then\n            if not pictureStoryReady",
          "\n        if replay then", "        if chapter == pictureStory or chapter == pictureEnding then\n"
          "            return pictureStoryReady(host, chapter, replay)\n        end")
    sub("        if chapter == pictureStory and not pictureStoryReady(host) then return false end",
        "        if (chapter == pictureStory or chapter == pictureEnding) and not pictureRoster(host) then return false end")
    sub("        if played[chapter.group] then return true end",
        "        if played[chapter.group] then return true end\n"
        "        if chapter == pictureEnding and not pictureStoryReady(host, chapter, false) then return false end")
    sub("        return host:try_write_save(slot, value)\n    end\n\n    return progress",
        "        local ok = host:try_write_save(slot, value)\n"
        "        if ok and chapter == pictureEnding then workCalendar:pictureFinished() end\n"
        "        return ok\n    end\n\n    return progress")
    for action in ("true", "false"):
        anchor = " then pictureStoryState(host, " + action + ") end"
        sub("if chapter == pictureStory" + anchor, "if chapter == pictureStory or chapter == pictureEnding" + anchor)
    block("        if chapters == room_story_chapters then\n            local canPlay = available",
          "\n        local nextChapter = available", MENU)
    block('            if chapters == room_story_chapters and host:pressed("picture-book-story") then',
          "\n                local chapter = progress:nextChapter(level)", SELECT)
    require(len(script.encode("utf8")) <= 1024**2, "Combined episode script exceeds 1 MiB")
    return project, document, script

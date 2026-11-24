"""Assemble the local achievement listeners in a prepared opening room."""

from tools.npr_room.build_story_signal_room import EXAMPLE
from tools.npr_room.build_work_calendar import replace_calendar_module


def source(name):
    return (EXAMPLE / name).read_text(encoding="utf-8").rstrip()


def section(program, start, end, replacement):
    if program.count(start) != 1 or program.count(end) != 1:
        raise ValueError(f"Expected one room achievement integration boundary: {start}")
    first, last = program.index(start), program.index(end)
    if last <= first:
        raise ValueError(f"Room achievement integration boundaries are reversed: {start}")
    return program[:first] + replacement.rstrip() + "\n\n" + program[last:]


def restore_on_update(timer):
    # Sealed projects may already contain older tutorial and timer listeners.
    restore = 'if chapter.category == 18 and progress:canStart(chapter, 1, true) then'
    if restore in timer and "local tutorialRetry" not in timer:
        before = '    if achievements then\n        for _, chapter in ipairs(chapters) do'
        timer = timer.replace(before, '    local tutorialRetry\n' + before, 1)
        award = 'achievements:once("COMPLETE_TUTORIAL_COUNT")'
        timer = timer.replace(restore + "\n                " + award, restore + "\n                tutorialRetry = 0", 1)
        timer = timer.replace("            " + award + "\n", "            tutorialRetry = not " + award + " and 1 or nil\n", 1)
        update = "    function player:update(dt, available, languageChanged)\n"
        canonical = source("story-player.lua")
        end = canonical.index("        presentation:update(dt)", canonical.index(update))
        if timer.count(update) != 1:
            raise ValueError("Expected the writable story update hook")
        timer = timer.replace(update, canonical[canonical.index(update):end])
    if 'local function syncTimerAchievement()' not in timer:
        return timer
    timer = timer.replace("local roomAchievements, timerAchievementSaved\n",
                          "local roomAchievements, timerAchievementSaved, timerAchievementRetry\n")
    timer = timer.replace('timerAchievementSaved = roomAchievements:once("COMPLETE_POMODORO_COUNT")\n    end',
                          'timerAchievementSaved = roomAchievements:once("COMPLETE_POMODORO_COUNT")\n'
                          '        timerAchievementRetry = not timerAchievementSaved and 1 or nil\n    end')
    timer = timer.replace("    timerAchievementSaved = false\n", "    timerAchievementSaved, timerAchievementRetry = false, nil\n")
    timer = timer.replace("        syncTimerAchievement()\n        statsOpen",
                          "        if roomAchievements and workCalendar:completed_timer() then timerAchievementRetry = 0 end\n        statsOpen")
    if "    if timerAchievementRetry then" not in timer:
        anchor = "    if workCalendar then workCalendar:recover() end"
        canonical = source("pomodoro.lua")
        end = canonical.index("    if roomOpening and", canonical.index(anchor))
        if timer.count(anchor) != 1:
            raise ValueError("Expected the writable timer update hook")
        timer = timer.replace(anchor, canonical[canonical.index(anchor):end].rstrip())
    return timer


def bind(timer):
    achievement = source("room-achievements.lua")
    timer = replace_calendar_module(timer, source("work-calendar.lua"))
    timer = section(timer, "function new_story_player(", "function new_story_music(", source("story-player.lua"))
    timer_source = source("pomodoro.lua")
    for start, updated, end in (
        ("local roomOpening, timerVoiceActive", "local roomOpening, timerVoiceActive", "local function durationText("),
        ("local function finish(midway)", "local function syncTimerAchievement()", "local function finishInterval("),
        ("function init()", "function init()", "    updateDisplay()\n    if new_room_opening then"),
    ):
        timer = section(timer, start, end, timer_source[timer_source.index(updated):timer_source.index(end)])
    timer = restore_on_update(timer)
    if "function new_room_achievements(" not in timer:
        timer = achievement + "\n\n" + timer
    return {"pomodoro.lua": timer.rstrip() + "\n", **{
        name: achievement + "\n\n" + source(name) + "\n" for name in ("notes.lua", "todo.lua")}}

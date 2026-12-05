"""Run the room controller's deterministic cases with the selected Lua binary."""

import argparse
import ctypes
from pathlib import Path


def run(library, scripts):
    lua = ctypes.CDLL(str(library.resolve()))
    pointer = ctypes.c_void_p
    lua.luaL_newstate.restype = pointer
    lua.luaL_openlibs.argtypes = [pointer]
    lua.luaL_openlibs.restype = None
    lua.luaL_loadbufferx.argtypes = [pointer, ctypes.c_char_p, ctypes.c_size_t,
                                   ctypes.c_char_p, ctypes.c_char_p]
    lua.lua_pcallk.argtypes = [pointer, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                              ctypes.c_ssize_t, pointer]
    lua.lua_tolstring.argtypes = [pointer, ctypes.c_int, pointer]
    lua.lua_tolstring.restype = ctypes.c_char_p
    lua.lua_close.argtypes = [pointer]
    lua.lua_close.restype = None

    state = lua.luaL_newstate()
    if not state:
        raise MemoryError("Could not create a Lua state")
    try:
        lua.luaL_openlibs(state)
        for script in scripts:
            chunk = script.read_bytes()
            label = ("@" + str(script)).encode("utf-8")
            if (lua.luaL_loadbufferx(state, chunk, len(chunk), label, b"t")
                    or lua.lua_pcallk(state, 0, 0, 0, 0, None)):
                raise RuntimeError(lua.lua_tolstring(state, -1, None).decode("utf-8", "replace"))
    finally:
        lua.lua_close(state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lua", type=Path, required=True)
    args = parser.parse_args()
    example = Path(__file__).resolve().parents[2] / "examples/npr-room"
    prop_track = example.parents[1] / "assets_public/scene_inspector/assets/prop-event-track.lua"
    run(args.lua, [prop_track, example / "assets/room-character-binding.lua",
                   example / "assets/room-window-operation.lua", example / "tests/room-window-operation.lua"])
    run(args.lua, [example / "assets/pomodoro.lua", example / "tests/pomodoro.lua"])
    run(args.lua, [example / "assets/room-toolbar.lua", example / "tests/room-toolbar.lua"])
    run(args.lua, [example / "assets/room-timer-presets.lua", example / "tests/room-timer-presets.lua"])
    run(args.lua, [example / "assets/room-dashboard.lua", example / "tests/room-dashboard.lua"])
    run(args.lua, [example / "assets/room-workstation.lua", example / "tests/room-workstation.lua"])
    run(args.lua, [example / "assets/timer-sound-settings.lua", example / "assets/timer-sound-menu.lua",
                   example / "tests/timer-sound-settings.lua"])
    run(args.lua, [example / "assets/habit-tracker.lua", example / "tests/habit-tracker.lua"])
    run(args.lua, [example / "assets/habit-tracker.lua", example / "assets/habit-calendar-menu.lua",
                   example / "assets/work-calendar.lua", example / "assets/pomodoro.lua",
                   example / "tests/habit-menu-exit.lua"])
    run(args.lua, [example / "assets/startup-flow.lua", example / "tests/startup-flow.lua"])
    run(args.lua, [example / "assets/notes.lua", example / "tests/notes.lua"])
    run(args.lua, [example / "assets/todo.lua", example / "tests/todo.lua"])
    run(args.lua, [example / "assets/work-calendar.lua", example / "tests/work-calendar.lua"])
    run(args.lua, [example / "assets/work-calendar.lua", example / "assets/pomodoro.lua",
                   example / "tests/work-calendar-timer.lua"])
    run(args.lua, [example / "assets/work-progression.lua", example / "tests/work-progression.lua"])
    run(args.lua, [example / "assets/work-progression.lua", example / "assets/work-calendar.lua",
                   example / "tests/work-progression-calendar.lua"])
    run(args.lua, [example / "assets/room-language.lua", example / "assets/room-voice.lua",
                   example / "assets/work-choice.lua", example / "tests/room-language.lua"])
    run(args.lua, [example / "assets/timer-voice-selector.lua", example / "assets/timer-voice-action.lua",
                   example / "tests/timer-voice-selector.lua"])
    run(args.lua, [example / "assets/room-voice.lua", example / "tests/idle-voice-face.lua"])
    run(args.lua, [example / "assets/room-wallet.lua", example / "tests/room-wallet.lua"])
    run(args.lua, [example / "tests/purchase-cue-recovery.lua"])
    run(args.lua, [example / "assets/room-window.lua", example / "tests/room-window.lua"])
    run(args.lua, [example / "assets/room-weather.lua", example / "tests/room-weather.lua"])
    run(args.lua, [example / "assets/sweets-window.lua", example / "tests/sweets-window.lua"])
    run(args.lua, [example / "assets/room-wallet.lua", example / "assets/room-window.lua",
                   example / "assets/ferris-window.lua", example / "tests/ferris-window.lua"])
    run(args.lua, [example / "assets/story-book-layout.lua", example / "assets/book-menu.lua",
                   example / "tests/story-book-layout.lua"])
    run(args.lua, [example / "assets/story-body.lua", example / "tests/story-body.lua"])
    run(args.lua, [example / "assets/story-desk.lua", example / "tests/story-desk.lua"])
    run(args.lua, [example / "assets/story-progress.lua", example / "assets/story-reader.lua",
                   example / "tests/story-reader.lua"])
    run(args.lua, [example / "assets/story-progress.lua", example / "assets/story-reader.lua",
                   example / "assets/story-player.lua", example / "tests/story-log-pages.lua"])
    run(args.lua, [example / "assets/story-progress.lua", example / "tests/story-work-level.lua"])
    run(args.lua, [example / "assets/story-dialogue.lua", example / "tests/story-dialogue.lua"])
    run(args.lua, [example / "assets/room-voice.lua", example / "tests/working-click.lua"])
    run(args.lua, [example / "assets/story-ambient.lua", example / "tests/story-ambient.lua"])
    run(args.lua, [example / "assets/story-music.lua", example / "tests/story-music.lua"])
    run(args.lua, [example / "assets/story-ending.lua", example / "tests/story-ending.lua"])
    run(args.lua, [example / "assets/story-frame-hold.lua", example / "tests/story-frame-hold.lua"])
    run(args.lua, [example / "assets/story-scene-cues.lua", example / "tests/story-scene-cues.lua"])
    run(args.lua, [example / "assets/story-noise.lua", example / "tests/story-unstable.lua"])
    run(args.lua, [example / "assets/story-camera.lua", example / "tests/story-camera.lua"])
    run(args.lua, [example / "assets/story-face.lua", example / "tests/story-face.lua"])
    run(args.lua, [example / "assets/story-face.lua", example / "tests/story-gaze.lua"])
    run(args.lua, [example / "assets/story-blackout.lua", example / "tests/story-blackout.lua"])
    run(args.lua, [example / "assets/story-blackout.lua", example / "tests/story-screen-move.lua"])
    run(args.lua, [example / "assets/story-blackout.lua", example / "assets/story-glitch.lua",
                   example / "tests/story-glitch.lua"])
    run(args.lua, [example / "assets/story-noise.lua", example / "tests/story-chromatic.lua"])
    run(args.lua, [example / "assets/window-settings.lua", example / "tests/window-settings.lua"])
    run(args.lua, [example / "assets/story-face.lua", example / "tests/story-plank.lua"])
    run(args.lua, [example / "assets/room-achievements.lua", example / "tests/room-achievements.lua"])
    run(args.lua, [example / "assets/room-achievements.lua", example / "assets/work-calendar.lua",
                   example / "assets/pomodoro.lua", example / "tests/room-timer-achievement.lua"])
    run(args.lua, [example / "assets/pomodoro.lua", example / "tests/phase-choice.lua"])
    run(args.lua, [example / "assets/story-progress.lua", example / "assets/birthday-story.lua",
                   example / "tests/birthday-story.lua"])
    run(args.lua, [example / "assets/room-achievements.lua", example / "assets/work-choice.lua",
                   example / "tests/work-choice-achievement.lua"])
    run(args.lua, [example / "assets/smalltalk.lua", example / "tests/smalltalk.lua"])
    run(args.lua, [example / "assets/smalltalk.lua", example / "assets/selftalk.lua", example / "tests/selftalk.lua"])
    run(args.lua, [example / "assets/birthday-profile.lua", example / "tests/birthday-profile.lua"])
    for room_tool in ("notes.lua", "todo.lua"):
        run(args.lua, [example / "assets/room-achievements.lua", example / "assets" / room_tool,
                       example / "tests/room-tool-achievement.lua"])
    print("Timer, room startup, tools, progression, story and platform fixture checks passed")


if __name__ == "__main__":
    main()

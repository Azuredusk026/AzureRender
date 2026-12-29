"""Add one optional story to a private Room copy, outside the main campaign ordering."""

from copy import deepcopy
from pathlib import Path
import uuid

from tools.npr_room.room_desk_book import GROUP, NODE, replace_once
from tools.npr_room.room_parity_audit import require
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.formal_story_motion_sources import read_animation_names, index_authored_story_motions
from tools.npr_room.formal_story_motion_graph import trigger_methods, project_motion_branches

KEY = "picture-book-story"
ACTOR = "room-source-bears-book"
AMBIENT = "story-ambient-2063"
MUSIC = ("Pieces of Memory", "a0645b8b74ffb0f45bd88ea22fe493c2")
SOUND = ("CookTypeB", "ebcfe702cc24de44abfd3c6c1d04eeb5")
MOTIONS = ("1102", "1600", "1601", "1602", "1603")
VARIANTS = ("body-with-novel", "body", "bottom", "cup", "face", "hair", "jacket", "pen", "socks", "top")
GRAPHS = ("humanoid-motion", "humanoid-source-events", *("native-layers-" + name for name in VARIANTS))


def audio_inputs(chapter, media, catalog, playback):
    """Verify per-row spoken audio, the chapter track and the cooking ambience."""
    commands = chapter["commands"]
    require(chapter["group"] == GROUP and chapter["category"] == 51 and chapter["episode"] == 1
            and [c["row"] for c in commands] == list(range(2052, 2074)), "Unexpected story program")
    expected = (("ChangeWindowView", ["Night", "1", "0", "0"]), ("PlayBGM", [MUSIC[0], "0.7", "0", "0"]),
                ("PlayAmbientBGM", [SOUND[0], "1", "0", "0"]))
    require(tuple((c["command"], c["arguments"]) for c in commands
                  if c["command"] not in {"Text", "ChangeMotion"}) == expected and commands[11]["row"] == 2063
            and commands[11]["command"] == "PlayAmbientBGM", "Unsupported special cue")
    voices = [item for item in commands if item["command"] == "Text"]
    require(len(media) == len(voices) == 17 and {c["audioGuid"] for c in voices} == {i["guid"] for i in media}
            and all(set(c["translations"]) == set(chapter["subtitle"]) for c in voices),
            "Expected seventeen localized voices")
    rows = {i["asset"]: i["guid"] for i in media}
    for category, (name, identity) in (("music", MUSIC), ("ambient", SOUND)):
        rows[category + "/" + str(uuid.UUID(identity)) + ".ogg"] = identity
        require(Path(catalog[identity]["source"]).stem == name, "Unexpected track name")
    require(len(rows) == 19, "Duplicate chapter audio route")
    inputs = {}
    for path, identity in rows.items():
        item = catalog[identity]
        digest = item["sha256"]
        require(item["media"] == "media/" + digest + ".ogg" and path.endswith(str(uuid.UUID(identity)) + ".ogg")
                and path.split("/")[0] in ("voice", "ambient", "music")
                and path == path.split("/")[0] + "/" + str(uuid.UUID(identity)) + ".ogg",
                "Invalid chapter clip path")
        native = playback[digest + ".ogg"]
        require(native["sampleRate"] == 48000 and native["frames"] > 0 and native["channels"] in (1, 2),
                "Invalid clip timing")
        inputs[path] = digest
    return inputs


def mount_motion(graph, base, model, chapter, hero):
    """Join authored triggers to the exact state and sampler table used by the room."""
    table = {}
    for i, row in enumerate(model["animations"]):
        inputs = {a["input"] for a in row["samplers"]}
        table[str(i)] = {"seconds": max(model["accessors"][k]["max"][0] for k in inputs)}
    layer = []
    for state in base["states"]:
        if state["name"].startswith("room-body-state-"):
            key = state["name"][len("room-body-state-"):]
            spec = graph["states"][key]
            layer.append(dict(id=key, path=spec["m_Name"], clipReference=spec["m_Motion"]["guid"],
                              bodyNativeAssembly=dict(nativeState=state["name"], clipIndex=state["clip"],
                                                      status="mounted")))
    require(len(layer) == len({n["id"] for n in layer}) == 364 and len(table) == 336, "Body model drift")
    source = {"layers": {"Base Layer": layer}}
    motions = index_authored_story_motions(read_animation_names(hero), [chapter], graph, source, base)
    additions = {k: v for k, v in motions.items() if "story-motion-" + k not in base["signals"]}
    require(set(additions) == set(MOTIONS), "Missing or repeated story trigger")
    result, routes, skipped = project_motion_branches(base, source, graph, table, additions, trigger_methods(hero))
    require(set(routes) == set(MOTIONS) and len(skipped) == len(MOTIONS)
            and all(x["edge"] == "1101743905223825669" and x["from"] == "1102494345407022765"
                    and x["to"] == "1102886857856239465" for x in skipped)
            and {str(x["motion"]) for x in skipped} == set(MOTIONS), "Unexpected unmapped authored transitions")
    require(set(result) == set(base) and {key for key in result if result[key] != base[key]} == {"branches", "signals"}
            and len(result["branches"]) == len(base["branches"]) + 893
            and len(result["signals"]) == len(base["signals"]) + 6, "Native motion merge drift")
    entries = {k: {field: data[field] for field in ("signal", "entry", "pulse") if data.get(field)}
               for k, data in routes.items()}
    return result, entries, skipped


def overlay_motion(motion, base, joined):
    require(all(motion[k] == base[k] for k in ("states", "branches", "signals", "timeline", "transitions")),
            "Unexpected skeleton or motion route")
    return {**motion, **{k: joined[k] for k in ("branches", "signals")}}


PROGRESS = '''local function pictureStoryReady(host)
    local data = host:read_save("room-unlocks")
    if type(data) ~= "table" or data[1] ~= 1 or type(data[2]) ~= "table" then return false end
    local seen = {}
    for _, group in ipairs(data[2]) do
        if type(group) ~= "string" or group == "" or seen[group] then return false end
        seen[group] = true
    end
    return completed_room_main_episode(host, room_main_groups) >= 10
end

local function pictureStoryState(host, playing)
    local marker = assert(host:find("story-ambient-2063"))
    marker:set("azure.task-state", "started", playing)
    local prop = assert(host:find("room-source-bears-book"))
    prop:set("azure.renderable", "visible", false)
    if playing then
        assert(host:find("room-decoration-picture-book")):set("azure.renderable", "visible", false)
    else
        roomBookMenu:restorePicture()
    end
end'''

CHOICE = '''        if chapters == room_story_chapters then
            local canPlay = available and pictureStoryReady(host)
            host:ui_visible("picture-book-story", canPlay)
            if canPlay then
                local lang = currentLanguage()
                host:ui_text("picture-book-story", pictureStory.title[lang] .. "  " .. pictureStory.subtitle[lang])
            end
        end'''

START = '''            if chapters == room_story_chapters and host:pressed("picture-book-story") then
                local replay = progress:canStart(pictureStory, level, true)
                story:start(pictureStory, level, replay, true)
            elseif host:pressed(prefix .. "start") then'''

CHECK = '''        if chapter == pictureStory then
            if not pictureStoryReady(host) then return false end
            local _, played = read()
            return played and (played[chapter.group] == true) == (replay == true)
        end'''

WEATHER = '''    local task = assert(self:find("story-ambient-2063"))
    if task:get("azure.task-state", "started") then
        apply_sky("Night")
        return
    end'''

STYLE = """
#picture-book-story { width: 34vh; padding: .9vh; margin-top: .7vh;
    text-align: left; white-space: normal; background-color: #3c304d; color: #ffedcf; tab-index: auto; }
#picture-book-story:hover, #picture-book-story:focus { background-color: #775881; }
"""


def mount_story(project, level, document, script, weather, chapter, motions):
    require(GROUP == chapter["group"] and set(motions) == set(MOTIONS)
            and KEY not in document and KEY not in script and KEY not in project["runtime"]["input"]
            and "pictureStory" not in script and AMBIENT not in weather, "Special chapter already mounted")
    entry = deepcopy(project)
    scene = deepcopy(level)
    nodes = [n["id"] for n in scene["nodes"]]
    require(nodes.count(ACTOR) == nodes.count(NODE) == 1 and AMBIENT not in nodes, "Book actor registration")
    scene["nodes"].append(dict(id=AMBIENT, components={
        "azure.audio-source": dict(type="azure.audio-source", version=1, data=dict(loop=True, volume=0)),
        "azure.task-state": dict(type="azure.task-state", version=1, data=dict(started=False, collected=0, doorOpened=False, completed=False)),
    }))
    entry["runtime"]["input"][KEY] = []
    end = 'data-action="picture-book-off"></button></div>'
    button = '<button id="picture-book-story" data-action="picture-book-story" style="display: none;"></button>'
    document = replace_once(document, end, end + button)
    document = replace_once(document, "#picture-book-category {", STYLE + "#picture-book-category {")
    weather = replace_once(weather, "    local desired = window_sky()", WEATHER + "\n    local desired = window_sky()")
    for name, identity, group, prefix in ((*MUSIC, "opening_tracks", "music"), (*SOUND, "opening_ambient", "ambient")):
        anchor = "local " + group + " = {"
        uri = "assets:/" + prefix + "/" + str(uuid.UUID(identity)) + ".ogg"
        require(lua_value(name) + "]=" not in script, "Duplicate story audio key")
        script = replace_once(script, anchor, anchor + "[" + lua_value(name) + "]=" + lua_value(uri) + ",")
    script = replace_once(script, "local roomBookMenu\n", "")
    anchor = "function new_story_progress(host, chapters)"
    special = "local roomBookMenu\nlocal pictureStory = " + lua_value(chapter)
    script = replace_once(script, anchor, special + "\n" + PROGRESS + "\n\n" + anchor)
    anchor = "    for _, chapter in ipairs(chapters) do authored[chapter.group] = chapter end"
    script = replace_once(script, anchor, anchor + "\n    if chapters == room_story_chapters then "
                          "authored[pictureStory.group] = pictureStory end")
    anchor = "    function progress:canStart(chapter, level, replay)\n        if authored[chapter.group] ~= chapter then return false end"
    script = replace_once(script, anchor, anchor + "\n" + CHECK)
    anchor = "    function progress:complete(chapter)"
    script = replace_once(script, anchor, anchor + "\n        if chapter == pictureStory and not pictureStoryReady(host) then return false end")
    for method, state in (("begin", "true"), ("finish", "false")):
        anchor = "        presentation:" + method + ("(chapter, replay)" if method == "begin" else "(chapter, replay, completed)")
        script = replace_once(script, anchor, anchor + "\n        if chapter == pictureStory then pictureStoryState(host, " + state + ") end")
    anchor = "    local function refreshMenu(level, available)"
    script = replace_once(script, anchor, anchor + "\n" + CHOICE)
    script = replace_once(script, '            if host:pressed(prefix .. "start") then', START)
    anchor = "    function menu:close()\n        if open then"
    script = replace_once(script, anchor, "    function menu:restorePicture() picture:refresh() end\n\n" + anchor)
    anchor = "local joinedStoryMotions = {"
    script = replace_once(script, anchor, anchor + lua_value(motions)[1:-1] + ",")
    require(len(script.encode("utf8")) <= 1024 * 1024, "Chapter exceeds timer script budget")
    return entry, scene, document, script, weather

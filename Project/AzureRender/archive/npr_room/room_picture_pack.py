"""Assemble a desk decoration and its optional source chapter for a private room preview."""

from pathlib import Path
import re

from .room_picture_cup import BUTTON, check_materials, cup_labels, mount_cup
from .room_picture_progress import LAST, MODE, SECOND, mount_ending, validate_ending
from .room_desk_book import GROUP, local_input, menu_labels, mount, source_model
from .room_parity_audit import checked, load, require
from .room_picture_story import GRAPHS, KEY, audio_inputs, mount_motion, mount_story, overlay_motion
from .story_chapters import compile_side_chapter
from .story_routes import COMMAND_ENUM, command_names

TIMER = "assets/pomodoro.lua"
WEATHER = "assets/window-time.lua"
HERO = "assets/heroine/"
ACTIONS = {"picture-book-on", "picture-book-off", KEY}
EXTENDED = ACTIONS | {MODE, SECOND, BUTTON}
GRAPH_FILES = {HERO + name + ".json" for name in GRAPHS}
VOICE = re.compile(r"assets/(music|voice)/[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}[.]ogg")


def source_inputs(original, dev):
    """Bind the extracted catalogs to one verified edition before evaluating the chapter."""
    script = original / "Assets/Scripts/Assembly-CSharp"
    masters = original / "Assets/App/BulbulAssets/MasterData/ScriptableObjects"
    inputs = {
        dev / "source-lock/story-inventory.json": "20021f5f8e2087916b99ce98cac00ec5ae408faf9c4283db74b27e42e72d6381",
        dev / "source-lock/animation-graph.json": "30799bb37e1d92757f94df4ee10a4a12876d2e259c009f4d8214ae75378cbdf6",
        dev / "audio-catalog/audio-catalog.json": "dafee766e3018037a7aff0e19611cdd5e78c77a50de5a964cb59172668b2c6f4",
        dev / "audio-playback/native-audio-report.json": "fa7472b040d9bc0c6dbac84aff786b1de9a438cffe8d452a4400f745c861a08a",
        script / "Bulbul/HeroineService.cs": "5dc8759387c99ba937aea1f8df36d34d4974ea31a4e2670db32cf35060a8d87e",
        script / "Bulbul/TimerCoreService.cs": "a76edcc585823744f7b6fafb61e3928ef2f3757095978e68a5764e398f4c6a2e",
        script / "Bulbul/FacilityPlayerLevel.cs": "ddb6ead2b86fbc7c3be5488b77d531b600b80e3bf00def0096e775b73c22dffb",
        masters / "GameParameterMaster.asset": "269248d0e7058acb7331e26240c165b073d123b5c6fd599389691d871746c4d0",
        original / COMMAND_ENUM: "fee6e58393e60418b679c7ab33062b3b06c630cfe5bb32e7ba1cd2296830bf4a",
        script / "Bulbul/ScenarioReader.cs": "a7a028293b9262d6e0400e40482a5beae54706e8943b77c31cac4ef7160addb2",
        script / "Bulbul/SpecialBearsRestaurantUtil.cs": "9245b9335357bf64155e305a8876f99c39f4af18521e7a629ca8d89eb8da7093",
        script / "SpecialService.cs": "b735bf280bed2b4a42e4b82db1c1d536c0246ec5b243c30e153539da2e28531c",
        masters / "Generated/UnlockDecorationMaster.asset": "04665c4cfbbd5a6db5cf928080725661b9fcc3ed44fc69d39ca9ec0a60bbdeae",
        masters / "DecorationMaster.asset": "9d2beabca442be7c73201a08eeaaa547659b3c40e3c7323675d8e7191f869597",
    }
    for path, digest in inputs.items():
        folder = dev if path.is_relative_to(dev) else original
        checked(local_input(folder, path.relative_to(folder)), digest)
    story = load(dev / "source-lock/story-inventory.json")
    for field, name in (("commands", "Novel"), ("groups", "ScenarioGroup"), ("localization", "Localization")):
        item = masters / "Generated" / (name + "Master.asset")
        checked(local_input(original, item.relative_to(original)), story["sourceSHA256"][field])
    hero = (script / "Bulbul/HeroineService.cs").read_text(encoding="utf-8-sig")
    names = command_names((original / COMMAND_ENUM).read_text(encoding="utf-8-sig"))
    return story, hero, names


def check_manifest(base, overrides, files, enabled, *, progression=False):
    """Check the packaged chapter without consulting the original project at launch."""
    require(type(enabled) is type(progression) is bool and (enabled or not progression)
            and len(overrides) == len(set(overrides)), "Invalid preview content flag")
    if not enabled:
        require(set(overrides) == base, "Unexpected project assembly")
        return
    fixed = base | GRAPH_FILES | {TIMER, WEATHER}
    extra = set(overrides) - fixed
    tracks = {k for k in extra if VOICE.fullmatch(k)}
    count = 34 if progression else 18
    require(len(tracks) == count and sum(k.startswith("assets/music/") for k in tracks) == 1
            and extra == tracks | {k + ".azmeta" for k in tracks}
            and fixed <= set(overrides) <= set(files) and len(files) == 3412 + count * 2, "Incomplete picture story bundle")


def overlay(original, dev, sources, edits, *, progression=False):
    """Return private inputs only. All approved files and source media stay read-only."""
    from .room_graphics_live import ENTRY, LEVEL, UI
    require(type(progression) is bool, "Invalid progression selection")
    require(len(sources) == 3412 and type(edits) is dict and set(edits) <= set(sources)
            and not set(edits) & (GRAPH_FILES | {TIMER, WEATHER}), "Unexpected room edition")
    level = edits[LEVEL]
    project = edits[ENTRY]
    require(project["startupScene"] == "assets:/boot.azurelevel" and project["materialStencil"] is True
            and len(level["nodes"]) == 616 and not EXTENDED & project["runtime"]["input"].keys(),
            "Expected an unmodified room route")
    story, hero, names = source_inputs(original, dev)
    audio = load(dev / "audio-catalog/audio-catalog.json")["slots"]
    playback = load(dev / "audio-playback/native-audio-report.json")["files"]
    chapter, media = compile_side_chapter(story, names, audio, playback, GROUP, 51)
    clips = audio_inputs(chapter, media, audio, playback)
    graph = load(dev / "source-lock/animation-graph.json")
    base = load(sources[HERO + "humanoid-motion.json"])
    model = load(sources[HERO + "body-with-novel.gltf"])
    joined, motions, _ = mount_motion(graph, base, model, chapter, hero)
    source_model(sources[LEVEL].parent)
    mounted = mount(project, level, edits[UI], sources[TIMER].read_text(encoding="utf8"),
                    menu_labels(story["localization"]))
    entry, scene, doc, timer, weather = mount_story(*mounted, sources[WEATHER].read_text(encoding="utf8"),
                                                    chapter, motions)
    expected = ACTIONS
    if progression:
        check_materials(original, sources[LEVEL].parent)
        ending, spoken = compile_side_chapter(story, names, audio, playback, LAST, 51)
        extra = validate_ending(ending, spoken, audio, playback)
        require(not clips.keys() & extra.keys(), "Repeated voice between episodes")
        clips.update(extra)
        entry, doc, timer = mount_ending(entry, doc, timer, chapter, ending)
        entry, scene, doc, timer, weather = mount_cup(entry, scene, doc, timer, weather, cup_labels(story["localization"]))
        expected = EXTENDED
    require(len(scene["nodes"]) == (620 if progression else 618) and scene["nodes"][:616] == level["nodes"]
            and scene["resources"][:-1] == level["resources"] and entry["id"] == project["id"]
            and entry["runtime"]["input"].keys() - project["runtime"]["input"].keys() == expected
            and all(not entry["runtime"]["input"][k] for k in expected), "Unexpected side effects")
    merged = {**edits, ENTRY: entry, LEVEL: scene, UI: doc, TIMER: timer, WEATHER: weather}
    for rel in GRAPH_FILES:
        merged[rel] = overlay_motion(load(sources[rel]), base, joined)
    ids = {load(path)["id"] for key, path in sources.items() if key.endswith(".azmeta")}
    audio_sources = {}
    for name, digest in clips.items():
        require(re.fullmatch("[0-9a-f]{64}", digest), "Unexpected audio digest")
        source = local_input(dev, "audio-catalog/media/" + digest + ".ogg")
        checked(source, digest)
        rel = "assets/" + name
        if name.startswith("ambient/"):
            checked(sources[rel], digest)
            continue
        identity = Path(name).stem
        require(VOICE.fullmatch(rel) and rel not in sources and rel + ".azmeta" not in sources
                and identity not in ids, "Existing picture story media")
        ids.add(identity)
        audio_sources[rel] = source, digest
        merged[rel + ".azmeta"] = dict(schemaVersion=1, id=identity, settings=dict(retainSourceSnapshot=False))
    check_manifest(set(edits), list(merged) + list(audio_sources),
                   sources.keys() | merged.keys() | audio_sources.keys(), True, progression=progression)
    require(sum(path.stat().st_size for path, _ in audio_sources.values()) < 16 * 1024**2, "Unexpected audio budget")
    return merged, audio_sources

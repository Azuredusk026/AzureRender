"""Translate Room drink callbacks and mount their original ambient samples."""
import json
from pathlib import Path
import re
import shutil

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.room_event_recipes import AMBIENT, MASTER, SCRIPT, ambient_sources, method_body, read_text
from tools.npr_room.room_ui_project import replace_once, update_ui_receipts
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.story_chapters import lua_value


def compile_drink(source):
    path = source / SCRIPT / "MotionSoundController.cs"
    sound = read_text(path)
    paths, sound_asset = ambient_sources(source)
    cues = {}
    for name in ("PlayMotionCupIceShakeAll", "PlayIcewaterSwirlGlassF"):
        body = method_body(sound, name)
        [slot] = AMBIENT.findall(body)
        if "ShouldPlayIceSound()" not in body and "PlayIceSound(" not in body:
            raise ValueError(f"Source ice cue lost its gate: {name}")
        cues[name] = [slot]
    for name in ("SmallMovement", "AfterDrinking"):
        field = "_cup" + name + "SoundTypes"
        array, = re.findall(r"\b" + field + r"\s*=\s*new AmbientSeType\[2\]\s*\{([^}]+)\}", sound)
        slots = AMBIENT.findall(array)
        if len(slots) != 2 or len(set(slots)) != 2:
            raise ValueError(f"Source cue needs two distinct slots: {field}")
        body = method_body(sound, "PlayCupSound" + ("For" if name == "SmallMovement" else "") + name)
        if "ShouldPlayIceSound()" not in body or field not in body:
            raise ValueError(f"Unexpected source shuffle: {field}")
        cues["PlayCupSound" + ("For" if name == "SmallMovement" else "") + name] = slots

    gates_path = source / SCRIPT / "HeroineDrinks.cs"
    owner_path = source / SCRIPT / "HeroineUseObjectController.cs"
    gates, owner = read_text(gates_path), read_text(owner_path)
    seconds, = re.findall(r"_iceMeltEndTimeSeconds = Time\.time \+ (\d+)f;", gates)
    amount, = re.findall(r"_drinkRemainAmount = (\d+);", method_body(gates, "PourDrinks"))
    if ("_drinkRemainAmount--" not in method_body(gates, "Drink")
            or "_drinks.Drink();" not in method_body(owner, "Drink")
            or "_drinks.PourDrinks();" not in method_body(owner, "PourDrinksFromCoffeeMaker")):
        raise ValueError("Source drink state transitions changed")
    ai_path = source / MASTER / "HeroineAIMaster.asset"
    ai = UnityScene(ai_path).read(11400000)
    probability = ai["LeaveChairData"]["ColdDrinkPourProbability"]
    if not 0 <= probability <= 100 or int(amount) <= 0 or int(seconds) <= 0:
        raise ValueError("Source drink configuration is outside its supported range")

    media = {}
    for slot in sorted({slot for pool in cues.values() for slot in pool}):
        guid, gain = sound_asset(slot)
        asset = source / "Assets/App/BulbulAssets/Audio/AmbientSE" / (slot + ".ogg")
        sidecar = asset.with_suffix(".ogg.meta")
        media_guid = META_GUID.search(read_text(sidecar))
        if not media_guid or media_guid[1] != guid:
            raise ValueError(f"Source audio GUID differs: {asset}")
        media[slot] = {"guid": guid, "gain": gain, "path": asset.relative_to(source).as_posix(), "sha256": digest(asset)}
    return {"capacity": int(amount), "meltSeconds": int(seconds), "coldChance": probability,
            "actions": {"Drink": "drink", "PourDrinksFromCoffeeMaker": "hot"}, "cues": cues, "media": media,
            "sources": {p.relative_to(source).as_posix(): digest(p)
                        for p in (path, gates_path, owner_path, ai_path, *paths)}}


def install(room, source):
    recipe = compile_drink(source)
    assets = room / "assets"
    level_path, lua_path = (assets / name for name in ("room.azurelevel", "pomodoro.lua"))
    if any(path.stat().st_nlink != 1 for path in (level_path, lua_path)):
        raise ValueError("Mount drink callbacks in an independent room copy")
    level = json.loads(level_path.read_bytes())
    script = read_text(lua_path)
    config = {key: value for key, value in recipe.items() if key not in {"media", "sources"}}
    existing = {node["id"] for node in level["nodes"]}
    files, emitters = {}, {}
    for name, row in recipe["media"].items():
        node = "room-ice-cue-" + row["guid"]
        relative = "source-cues/ice-" + row["guid"] + ".ogg"
        path = assets / relative
        if node in existing or path.exists():
            raise ValueError(f"Duplicate ice cue: {name}")
        level["nodes"].append({"id": node, "components": {"azure.audio-source": {"type": "azure.audio-source",
            "version": 1, "data": {"asset": "assets:/" + relative, "volume": row["gain"], "loop": False}}}})
        emitters[name] = node
        files[path] = row
    config["cues"] = {name: [emitters[slot] for slot in pool] for name, pool in recipe["cues"].items()}
    native = Path(__file__).with_name("room_drink_callbacks.lua").read_text(encoding="utf-8")

    start = "local function new_source_animation_bridge(host, sounds, sashClips, onTimerCue, observe)\n"
    script = replace_once(script, start, native + "\nlocal roomDrinks = " + lua_value(config) + "\n" + start
                          + "    local drink = new_room_drink_callbacks(host, roomDrinks, math.random)\n")
    script = replace_once(script, "        interactions.tick(dt)\n", "        interactions.tick(dt)\n        drink.tick(dt)\n")
    claim = "            applied = applied or batch.dispatch(event)\n"
    script = replace_once(script, claim, claim + "            if not applied then applied, detail = drink.dispatch(event) end\n")
    if len(script.encode("utf-8")) > 1024**2:
        raise ValueError("Room program exceeds its byte budget")
    before = {kind: digest(path) for kind, path in (("level", level_path), ("lua", lua_path))}
    for target, row in files.items():
        origin = source / row["path"]
        if digest(origin) != row["sha256"]:
            raise ValueError(f"Source audio changed during assembly: {origin}")
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(origin, target)
        if target.stat().st_nlink != 1 or digest(target) != row["sha256"]:
            raise ValueError(f"Invalid independent audio output: {target}")
    write(level_path, level)
    lua_path.write_text(script, encoding="utf-8", newline="\n")
    update_ui_receipts(room, levelSHA256=(before["level"], digest(level_path)),
                       luaSHA256=(before["lua"], digest(lua_path)))
    write(room / "drink-callback-receipt.json", recipe | {"emitters": emitters, "luaSHA256": digest(lua_path),
                                                        "levelSHA256": digest(level_path)})

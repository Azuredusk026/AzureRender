"""Build a private, read-only dialogue route from a contiguous group-local source range."""
import argparse
import json
from pathlib import Path
import tempfile
from uuid import NAMESPACE_URL, uuid5

from tools.npr_room.build_voice_room import LANGUAGES
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import stage_live_audio_media
from tools.npr_room.story_chapters import compile_chapters, lua_value
from tools.npr_room.story_dialogue_room import talk_speed
from tools.npr_room.story_routes import COMMAND_ENUM, command_names

ASSETS = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"


def build(source, inventory, audio_catalog, audio_probe, group, first, last, language, output):
    story = json.loads(inventory.read_bytes())
    positions = story["commandsByGroup"][group]
    begin, end = positions.index(first), positions.index(last)
    if begin > end:
        raise ValueError("The final source row must follow the first row")
    story["commandsByGroup"][group] = positions[begin:end + 1]
    names = command_names((source / COMMAND_ENUM).read_text(encoding="utf-8-sig"))
    chapters, media = compile_chapters(story, names, json.loads(audio_catalog.read_bytes())["slots"],
                                      json.loads(audio_probe.read_bytes())["files"], [group])
    speeds, parameters = talk_speed(source)
    chapter, = chapters
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        project = Path(staging) / "route"
        assets = project / "assets"
        assets.mkdir(parents=True)
        stage_live_audio_media(source, media, assets)
        script = "local room_story_chapters = " + lua_value(chapters)
        script += "\nlocal route_language = " + lua_value(language)
        script += "\nlocal route_caption_speeds = " + lua_value(speeds)
        sources = ["story-reader.lua", "story-dialogue.lua", "story-route-preview.lua"]
        (assets / "route.lua").write_bytes(b"\n".join([script.encode(), *[(ASSETS / s).read_bytes() for s in sources]]))
        style, controls = (ASSETS / "story-player.rml").read_text("utf-8").split("</style>")
        style += "\n#opening-story-options { bottom: 245dp; }"
        (assets / "route.rml").write_text('<rml><head><style>body { width:100%; height:100%; '
            'font-family:LatoLatin; background-color:#192530; color:white; }' + style +
            '</style></head><body>' + controls + '</body></rml>', encoding="utf-8")
        actions = ["start", "next", *(f"option-{i}" for i in range(1, 5))]
        write(project / "project.azureproject", {"schemaVersion": 1, "id": str(uuid5(NAMESPACE_URL,
              f"azurerender:story-preview:{group}:{first}:{last}")), "name": chapter["title"][language],
              "mounts": [{"name": "assets", "path": "assets"}], "startupScene": "assets:/room.azurelevel",
              "runtime": {"schemaVersion": 1, "input": {"opening-story-" + a: [] for a in actions}, "systems": []}})
        nodes = []
        for name, kind, data in [("story", "azure.script", {"asset": "assets:/route.lua"}),
                                ("story-ui", "azure.game-ui", {"asset": "assets:/route.rml"}),
                                ("opening-story-voice", "azure.audio-source", {"volume": .5})]:
            nodes.append({"id": name, "components": {kind: {"type": kind, "version": 1, "data": data}}})
        write(assets / "room.azurelevel", {"schemaVersion": 1, "id": "story-route", "sceneType": "sample",
                                           "resources": [], "lights": [], "nodes": nodes})
        write(project / "route-receipt.json", {"group": group, "first": first, "last": last,
              "inventorySHA256": digest(inventory), "parameterSHA256": parameters,
              "voices": {str(r["row"]): r["asset"] for r in chapter["commands"] if r.get("asset")},
              "sourceRows": [{"row": r["row"], "id": r["id"], "command": r["command"]} for r in chapter["commands"]],
              "scriptSHA256": digest(assets / "route.lua"), "language": language})
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("source", "inventory", "audio-catalog", "audio-probe", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    cli.add_argument("--group", required=True)
    for arg in ("first", "last"):
        cli.add_argument("--" + arg, type=int, required=True)
    cli.add_argument("--language", choices=LANGUAGES, default="ZhHans")
    build(**vars(cli.parse_args()))

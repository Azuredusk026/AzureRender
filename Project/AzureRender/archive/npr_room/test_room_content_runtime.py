"""Exercise generated Room content with a pinned Lua host, independent of graphics."""

from argparse import ArgumentParser
from pathlib import Path

from .room_graphics_live import sha
from .room_parity_audit import checked, load, require, Script
from .room_quality_preview import RECEIPT, preview_root
from .room_script_data import BLOCKS, LIBRARY, manifest, table_file
from .story_chapters import lua_value
from .test_pomodoro_runtime import run


def fixture_tables(project, files):
    """Recreate the v2 entity inputs for the in-memory Lua tests."""
    def read(name):
        path = project / name
        require(path == path.resolve(strict=True) and path.is_relative_to(project), "Redirected table input")
        checked(path, files[name])
        return load(path)

    require(read(LIBRARY) == manifest(BLOCKS), "Unexpected content manifest")
    tables = {}
    for key in BLOCKS:
        data = read(table_file(key))
        require(set(data) == {"schemaVersion", "value"} and type(data["schemaVersion"]) is int
                and data["schemaVersion"] == 1, "Unexpected data table version")
        tables[key] = data["value"]
    return "datasets = " + lua_value(tables) + "\n"


def exercise(folder, digest):
    private = preview_root(folder) / "private"
    checked(private / RECEIPT, digest)
    receipt = load(private / RECEIPT)
    inventory = receipt["materialized"]
    require(inventory["scriptTables"] is True, "Expected a data-backed controller")
    handoff = Path(receipt["handoff"])
    checked(handoff, receipt["digest"])
    host = load(handoff)
    library = Path(host["runtime"]) / "lua.dll"
    checked(library, host["files"][str(library)])
    checked(private / "inputs.json", inventory["inputs"])
    files = load(private / "inputs.json")

    def source(name):
        path = private / "p" / name
        require(path == path.resolve(strict=True) and path.is_relative_to(private / "p"), "Redirected test input")
        checked(path, files[name])
        return path

    controller = source("assets/pomodoro.lua")
    # A pure Lua fixture covers the selectors. Native loading is covered separately by CTest and Player.
    code = fixture_tables(private / "p", files) + controller.read_text(encoding="utf-8")
    fixtures = ["test_room_main_story.lua"]
    if "phaseVoices" in inventory:
        fixtures.append("test_room_phase_voice.lua")
    if "restVoices" in inventory:
        fixtures.append("test_room_rest_voice.lua")
    if "extraVoices" in inventory:
        fixtures.append("test_room_extra_story.lua")
    if "smallTalkVoices" in inventory:
        fixtures.append("test_room_smalltalk.lua")
    for name in fixtures:
        test = Path(__file__).with_name(name)
        run(library, [Script(code + "\n" + test.read_text(encoding="utf-8"))])
        print(name, "passed", sha(test))
    if "extraVoices" in inventory:
        from .room_picture_pack import WEATHER
        test = Path(__file__).with_name("test_room_story_windows.lua")
        prelude = "local room_story_chapters = datasets.chapters.main\nlocal expectPicture = "
        prelude += "true\n" if receipt.get("pictureStory") else "false\n"
        run(library, [Script(code), Script(prelude + source(WEATHER).read_text(encoding="utf8")
                                           + "\n" + test.read_text(encoding="utf8"))])
        print(test.name, "passed", sha(test))
    if "environmentShop" in inventory:
        from .room_environment_shop import AMBIENT, verify
        verify(inventory, files)
        test = Path(__file__).with_name("test_room_environment_shop.lua")
        run(library, [Script(source(AMBIENT).read_text(encoding="utf8") + "\n" + test.read_text(encoding="utf8"))])
        print(test.name, "passed", sha(test))
    print("controller", sha(controller), "inputs", inventory["inputs"])


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--digest", required=True)
    arguments = parser.parse_args()
    exercise(arguments.run, arguments.digest)

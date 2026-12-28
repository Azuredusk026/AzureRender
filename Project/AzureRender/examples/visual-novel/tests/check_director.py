"""Execute the project dataset and director with the Lua shared library used by Player."""
import argparse
import ctypes as c
import json
from pathlib import Path
from xml.etree import ElementTree


def story_fixture(project):
    def read(name):
        return json.loads((project/name).read_text(encoding="utf8"))
    data = read("project.azureproject")
    assert data["runtime"]["systems"] == [] and not list((project/"assets").rglob("*.lua"))
    stage, relay, score = read("assets/platform.azurelevel")["nodes"]
    assert relay["id"] == "signal-relay"
    assert relay["components"]["azure.audio-source"]["data"]["asset"] == "assets:/relay.wav"
    assert score["id"] == "last-train"
    assert score["components"]["azure.audio-source"]["data"]["asset"] == "assets:/last-train.wav"
    import wave
    for name, frames in [("relay", 11520), ("last-train", 230400)]:
        with wave.open(str(project/"assets"/(name+".wav")), "rb") as clip:
            assert clip.getnchannels() == 1 and clip.getsampwidth() == 2
            assert clip.getframerate() == 48000 and clip.getnframes() == frames
            assert any(clip.readframes(frames))
    components = stage["components"]
    assert components["azure.script"]["data"] == {"asset": "engine:/assets_public/visual-novel/director.lua",
                                                  "librarySet": "assets:/story.azlualibs"}
    assert components["azure.game-ui"]["data"]["asset"] == "assets:/platform.azure2d"
    assert read("assets/story.azlualibs") == {
        "schemaVersion": 2, "libraries": ["engine:/assets_public/visual-novel/story.lua"],
        "tables": [{"name": "story", "asset": "assets:/story.azluadata"}]}
    document = read("assets/story.azluadata")
    assert document["schemaVersion"] == 1 and document["value"]["storyVersion"] == 2
    story = document["value"]
    scene = read("assets/platform.azure2d")
    assert story["skin"]["ui"] == scene["ui"]
    panel = ElementTree.parse(project/"assets"/scene["ui"])
    elements = {e.get("id") for e in panel.iter()}
    assert {story["skin"]["root"], "vn-text", "vn-speaker", "vn-status"} <= elements
    actions = {e.attrib["data-action"] for e in panel.iter() if "data-action" in e.attrib}
    assert actions | {"vn-hotspot-1"} == data["runtime"]["input"].keys()
    assert not any(name.startswith("vn-hotspot-") for name in actions)
    return story


def lua_literal(value):
    if isinstance(value, dict):
        return "{" + ",".join("[" + lua_literal(k) + "]=" + lua_literal(v) for k,v in value.items()) + "}"
    if isinstance(value, list):
        return "{" + ",".join(map(lua_literal,value)) + "}"
    if isinstance(value, str):
        return '"' + "".join(f"\\{b:03}" for b in value.encode()) + '"'
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return repr(value)
    raise ValueError("Unsupported dataset value")


def run(library, source):
    lua = c.CDLL(str(library.resolve()))
    def api(name, restype, *args):
        fn = getattr(lua,name)
        fn.restype,fn.argtypes = restype,args
        return fn
    ptr, raw = c.c_void_p, c.c_char_p
    state = api("luaL_newstate",ptr)()
    if not state:
        raise MemoryError("Cannot create Lua state")
    try:
        api("luaL_openlibs",None,ptr)(state)
        load = api("luaL_loadbufferx",c.c_int,ptr,raw,c.c_size_t,raw,raw)
        execute = api("lua_pcallk",c.c_int,ptr,c.c_int,c.c_int,c.c_int,c.c_ssize_t,ptr)
        if load(state,source,len(source),b"@director_test.lua",b"t") or execute(state,0,0,0,0,None):
            error = api("lua_tolstring",raw,ptr,c.c_int,ptr)(state,-1,None)
            raise RuntimeError(error.decode("utf-8","replace"))
    finally:
        api("lua_close",None,ptr)(state)


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("library",type=Path)
    args=parser.parse_args()
    here=Path(__file__).resolve().parent
    public=here.parents[2]/"assets_public/visual-novel"
    director=(public/"director.lua").read_text(encoding="utf8")
    fixture=json.loads((here/"panel.azluadata").read_text(encoding="utf8"))["value"]
    harness=(here/"director_test.lua").read_text(encoding="utf8")
    run(args.library,("director="+lua_literal(director)+"\nfixture="+lua_literal(fixture)+"\n"+harness).encode())
    story=(public/"story.lua").read_text(encoding="utf8")
    scene=story_fixture(here.parent)
    run(args.library, ("director="+lua_literal(director)+"\nstoryLibrary="+lua_literal(story)
        +"\nfunction fixture() return "+lua_literal(scene)+" end\n"
        +(here/"story_test.lua").read_text(encoding="utf8")).encode())
    libraries = [(public/name).read_text(encoding="utf8")
                 for name in ("story.lua", "journal.lua", "localization.lua", "reader.lua", "director.lua")]
    run(args.library, ("libraries="+lua_literal(libraries)+"\nfunction fixture() return "+lua_literal(scene)
        +" end\n"+(here/"reader_test.lua").read_text(encoding="utf8")).encode())
    print("Visual novel director v1, Story v2 and player contracts passed.")

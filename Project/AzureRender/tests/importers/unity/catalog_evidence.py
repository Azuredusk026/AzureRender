"""Replay catalog services against a generated package without opening the GPU or a real save."""
import argparse
import ctypes as c
from hashlib import sha256
import json
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
IMPORTER = HERE.parents[2] / "tools" / "importers" / "unity"


def literal(obj):
    """Pass declarative data to the harness. Never execute scripts from the inspected project."""
    if obj is None:
        return "nil"
    if isinstance(obj, str):
        return '"' + re.sub(r'[\x00-\x1f"\\]', lambda x: f'\\{ord(x[0]):03}', obj) + '"'
    if isinstance(obj, (float, int)):
        return json.dumps(obj, allow_nan=False)
    if isinstance(obj, list):
        return "{" + ",".join(map(literal, obj)) + "}"
    if isinstance(obj, dict):
        return "{" + ",".join("[" + literal(k) + "]=" + literal(v) for k, v in obj.items()) + "}"
    raise TypeError(type(obj))


def execute(library, text):
    lua = c.CDLL(str(library.resolve(strict=True)))
    pointer, string, integer, size = c.c_void_p, c.c_char_p, c.c_int, c.c_size_t

    def api(name, result, *params):
        fn = getattr(lua, "lua" + name)
        fn.argtypes, fn.restype = params, result
        return fn

    state = api("L_newstate", pointer)()
    if not state:
        raise MemoryError("Cannot allocate Lua state")
    try:
        api("L_openlibs", None, pointer)(state)
        blob = text.encode("utf8")
        load = api("L_loadbufferx", integer, pointer, string, size, string, string)
        call = api("_pcallk", integer, pointer, integer, integer, integer, c.c_ssize_t, pointer)
        error = load(state, blob, len(blob), b"catalog", b"t") or call(state, 0, 1, 0, 0, None)
        output = api("_tolstring", string, pointer, integer, pointer)(state, -1, None)
        if not output or error:
            raise ValueError((output or b"Lua replay did not return its observations").decode("utf8", "replace"))
        return json.loads(output)
    finally:
        api("_close", None, pointer)(state)


def read(path):
    return json.loads(path.read_bytes())


class Catalog:
    def __init__(self, project):
        self.assets = (project / "assets").resolve(strict=True)
        self.hashes = {}
        manifest = read(project / "unity-import.json")
        mount, = manifest["uiMounts"]
        libs = self.load(mount["librarySet"])
        self.libraries = set(libs["libraries"])
        tables = {record["name"]: self.load(record["asset"])["value"] for record in libs["tables"]}
        self.master, self.view = tables["master"], tables["canvas"]
        self.scene = self.load(read(project / "project.azureproject")["startupScene"])

    def asset(self, name):
        if not name.startswith("assets:/"):
            raise ValueError("Expected a mounted asset")
        path = (self.assets / name[8:]).resolve(strict=True)
        if not path.is_relative_to(self.assets) or not path.is_file():
            raise ValueError("Invalid asset " + name)
        return path

    def load(self, name):
        raw = self.asset(name).read_bytes()
        self.hashes[name] = sha256(raw).hexdigest()
        return json.loads(raw)

    def runtime(self, name, *companions, published=True):
        names = (name, *companions)
        text = "\n".join((IMPORTER / f"runtime_{k}.lua").read_text("utf8") for k in names)
        ref = f"assets:/runtime-{name}.lua"
        if published and (ref not in self.libraries or self.asset(ref).read_text("utf8") != text):
            raise ValueError("Outdated or unmounted library " + ref)
        self.hashes[ref] = sha256(text.encode("utf8")).hexdigest()
        return "do\n" + text + "\nend\n"

    def bindings(self):
        view, master = self.view, self.master
        lighting = self.scene["lightingVariants"]
        nodes = {n["id"]: list(n["components"]) for n in self.scene["nodes"]}
        if len(nodes) != len(self.scene["nodes"]):
            raise ValueError("Duplicate scene node")
        windows = {e["key"]: e["window"] for e in master["environments"] if "window" in e}
        sky = lighting["skyViews"]
        actual = {e["name"]: i for i, e in enumerate(sky["entries"])}
        if (not windows or actual != view["skyViews"]["targets"] or actual.keys() != windows.keys()
                or len(sky["entries"]) != len(windows) or sky["selector"] != view["skyViews"]["selector"]):
            raise ValueError("Sky selector does not match the mounted catalog")
        for entry in sky["entries"]:
            for key in entry["activeNodes"]:
                if "azure.renderable" not in nodes.get(key, []):
                    raise ValueError("Unbound window renderer " + key)
        periods = {item["lightingScenario"]["preset"]: i for i, item in enumerate(lighting["entries"])}
        if (periods != {name: item["index"] for name, item in view["lighting"]["targets"].items()}
                or lighting["selector"] != view["lighting"]["selector"]
                or set(periods) != set(view["scenery"]["periods"].values())):
            raise ValueError("Lighting selector does not match the mounted catalog")
        for group in ("loops", "events"):
            for clip in master[group]:
                self.asset(clip["asset"])
        return {key: dict.fromkeys(fields, True) for key, fields in nodes.items()}


def replay(data, library, published):
    master = {k: data.master[k] for k in ("environments", "loops", "events", "skins", "models", "economy")}
    view = {k: data.view[k] for k in ("lighting", "scenery", "skyViews", "mixer", "equipment")}
    cues = [[row["args"][:2] for row in ch["rows"] if row["op"] == "ChangeWindowView"]
            for ch in data.master["chapters"]]
    groups = [("progress",), ("mixer", "score") if view["mixer"].get("score") else ("mixer",),
              ("scenery",), ("equipment",)]
    program = "".join(data.runtime(*item, published=published) for item in groups)
    for name, value in (("master", master), ("view", view), ("components", data.bindings()),
                        ("stories", list(filter(bool, cues)))):
        program += "local " + name + "=" + literal(value) + "\n"
    result = execute(library, program + (HERE / "replay_catalog.lua").read_text("utf8"))
    return {"verifiedPublishedScripts": published, "host": "Lua/service", "results": result,
            "hashes": data.hashes}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path, help="Trusted engine Lua shared library")
    parser.add_argument("--source", action="store_true", help="Test source code before republishing")
    args = parser.parse_args()
    print(json.dumps(replay(Catalog(args.project), args.lua, not args.source), indent=2))

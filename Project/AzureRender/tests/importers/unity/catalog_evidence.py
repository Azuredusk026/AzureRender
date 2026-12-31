"""Replay catalog services against a generated package without opening the GPU or a real save."""
import argparse
import ctypes as c
from hashlib import sha256
import json
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
RUNTIME = HERE.parents[2] / "assets_public/importers/unity/runtime"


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


def emitter_coverage(windows, periods, entries, nodes, roots):
    """Validate source identities independently of the reported particle counts."""
    def silent(draw):
        # A grouping root may own a renderer with zero emission. Require both
        # rates to be constant zero and an explicitly empty burst schedule.
        data = draw.get("particle", {}).get("modules", {}).get("EmissionModule", {})
        rates = [data.get(k, {}) for k in ("rateOverTime", "rateOverDistance")]
        return (int(data.get("m_BurstCount", -1)) == 0 and data.get("m_Bursts") == []
                and all(int(r.get("minMaxState", -1)) == 0 and float(r.get("scalar", -1)) == 0 for r in rates))

    expected, silent_ids = {}, {}
    for key, window in windows.items():
        if key in periods:
            continue
        expected[key], silent_ids[key] = set(), set()
        for draw in window["renderers"]:
            if draw.get("enabled") and draw.get("emitter"):
                target = silent_ids[key] if silent(draw) else expected[key]
                target.add(str(draw["emitter"]))
    eligible = {key for key, ids in expected.items() if ids}
    occupied, summary = set(), {}
    for entry in entries:
        key = entry["name"]
        pools = {n for n in entry["activeNodes"] if "azure.particle-emitter" in nodes[n]["components"]}
        if (len(entry["activeNodes"]) != len(set(entry["activeNodes"])) or pools & occupied
                or bool(pools) != (key in eligible)):
            raise ValueError("Incorrect view ownership for " + key)
        if not pools:
            continue
        sources, count = set(), 0
        for node in pools:
            match = re.fullmatch(r"particle-(-?\d+)-\d+", node)
            if not match:
                raise ValueError("Missing source identity for " + node)
            sources.add(match[1])
            data = nodes[node]["components"]["azure.particle-emitter"]["data"]
            for ref in ("birthSource", "clockNode"):
                if ref in data and data[ref] not in pools:
                    raise ValueError("Cross-view particle dependency in " + key)
            count += roots(nodes[node]["resourceId"])
        if sources != expected[key] or count < len(pools):
            raise ValueError("Incorrect source coverage for " + key)
        occupied.update(pools)
        summary[key] = dict(emitters=len(sources), pools=len(pools), slots=count)
        if silent_ids[key]:
            summary[key]["zeroEmission"] = sorted(silent_ids[key])
    all_nodes = {k for k, n in nodes.items() if "azure.particle-emitter" in n["components"]}
    if occupied != all_nodes or summary.keys() != eligible:
        raise ValueError("Unmatched particle nodes or groups")
    return summary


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
        if name == "actor":
            bound = bool(self.view.get("actor", {}).get("departures"))
            if companions or bound != bool(self.master.get("departures")):
                raise ValueError("Inconsistent actor binding")
            companions = ("departures",) if bound else ()
            if self.view.get("actor", {}).get("cycle"):
                companions += ("activities",)
        names = (name, *companions)
        text = "\n".join((RUNTIME / f"runtime_{k}.lua").read_text("utf8") for k in names)
        ref = f"assets:/runtime-{name}.lua"
        if published and (ref not in self.libraries or self.asset(ref).read_text("utf8") != text):
            raise ValueError("Outdated or unmounted library " + ref)
        self.hashes[ref] = sha256(text.encode("utf8")).hexdigest()
        return "do\n" + text + "\nend\n"

    def particles(self):
        adapter = self.load("assets:/runtime-adapters.azluadata")
        scenery = adapter["scenery"]
        source = self.load(scenery["source"])
        if self.hashes[scenery["source"]] != scenery["sha256"]:
            raise ValueError("Window sources differ from the assembly")
        assets = {row["id"]: row["asset"] for row in self.scene["resources"]}
        nodes = {row["id"]: row for row in self.scene["nodes"]}
        counts = {}

        def roots(key):
            if key not in counts:
                doc = self.load(assets[key])
                active = doc["scenes"][doc.get("scene", 0)]["nodes"]
                if active != list(range(len(doc["nodes"]))):
                    raise ValueError("Incomplete particle palette")
                counts[key] = len(active)
            return counts[key]

        stats = emitter_coverage(source["windows"], self.view["scenery"]["periods"],
                                 self.scene["lightingVariants"]["skyViews"]["entries"], nodes, roots)
        observed = scenery["emittersByShader"]
        if observed["pending"] or sorted(stats) != observed["groups"]:
            raise ValueError("Incomplete particle group inventory")
        report = adapter["residentLighting"]["windowParticles"]
        for key in ("pools", "slots"):
            if report[key] != sum(row[key] for row in stats.values()):
                raise ValueError("Incorrect particle totals")
        return stats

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


def movements(data, library, published):
    actor = data.view.get("actor", {})
    if not actor.get("weights"):
        return {}
    node, = [n for n in data.scene["nodes"] if n["id"] == actor["node"]]
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    states = {q["name"] for q in graph["states"]}
    expected = 0
    for phase, plan in actor["weights"].items():
        base = actor["phases"][phase]["state"]
        for action in plan["choices"]:
            expected += action["add"] > 0
            trigger = action.get("trigger")
            test = dict(parameter=trigger or actor["input"], op="==", value=True if trigger else action["value"])
            targets = [q["to"] for q in graph["transitions"] if q["from"] == base and q.get("conditions") == [test]]
            if targets != action["path"][:1] or not set(action["path"]).issubset(states):
                raise ValueError("Unbound weighted motion")
    script = data.runtime("actor", published=published) + "local actor=" + literal(actor) + "\n"
    result = execute(library, script + (HERE / "replay_weights.lua").read_text("utf8"))
    if result["actions"] != expected:
        raise ValueError("Uncovered weighted motion")
    return result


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
            "motions": movements(data, library, published),
            "particleGroups": data.particles() if published else {}, "hashes": data.hashes}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path, help="Trusted engine Lua shared library")
    parser.add_argument("--source", action="store_true", help="Test source code before republishing")
    args = parser.parse_args()
    print(json.dumps(replay(Catalog(args.project), args.lua, not args.source), indent=2))

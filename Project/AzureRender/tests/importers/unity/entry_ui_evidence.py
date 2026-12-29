"""Run the published scene chain through native level loading, game input, audio and Lua."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess

from arrival_evidence import Package, read


def validate_activations(stages, observed):
    if len(stages) != len(observed) or not observed:
        raise ValueError("Incomplete native activation trace")
    for index, (expected, item) in enumerate(zip(stages, observed)):
        if (any(expected[key] != item[key] for key in ("asset", "document")) or
                item["revision"] != observed[0]["revision"] + index):
            raise ValueError("Unexpected scene or UI activation")
        if index+1 < len(stages) and (item["ready"] != stages[index+1]["asset"] or item["frames"] < 1):
            raise ValueError("Unverified preload")


def validate_samples(plan, samples):
    if len(samples) != 4 or len(set(plan["voices"])) != 2 or plan["sky"] == plan["preview"]:
        raise ValueError("Missing or ambiguous observations")
    last = 0
    for i, sample in enumerate(samples):
        song, voice = sample["music"], sample["voice"]
        if not song["playing"] or song["asset"] != plan["song"] or not (last < song["seconds"]):
            raise ValueError("Track stopped or restarted")
        last = song["seconds"]
        if i < 2:
            if (sample["sky"] != plan["preview"] or voice["asset"] != plan["voices"][i]
                    or not voice["playing"] or not (voice["seconds"] > 0)):
                raise ValueError("Missing or stale speech cue")
        elif (sample["clip"] != plan["idle"] or sample["state"] != plan["state"]
              or voice["playing"] or sample["sky"] != plan["sky"]):
            raise ValueError("Incomplete room restoration")


def prepare(project, width):
    manifest = read(project/"unity-import.json")
    entry = project/"entry.azureproject"
    if sha256(entry.read_bytes()).hexdigest() != manifest["outputs"][entry.name]:
        raise ValueError("Unpublished entry")
    config = read(entry)
    data = Package(project/"assets", manifest["outputs"])
    flow = data.load("assets:/runtime-adapters.azluadata")["sceneFlow"]
    levels = flow["levels"]
    if ([r["name"] for r in levels] != flow["activation"] or levels[0]["asset"] != config["startupScene"]
            or [r["stage"] for r in levels] != ["boot", "assets", "entry", "transition", "content"]):
        raise ValueError("Unexpected entry order")
    stages, slots = [], set()
    for i, row in enumerate(levels):
        level = data.load(row["asset"])
        owner, = [n["components"] for n in level["nodes"] if "azure.game-ui" in n["components"]]
        document, module = owner["azure.game-ui"]["data"], owner["azure.script"]["data"]
        if not document["enabled"] or b'id="flow-canvas"' not in data.raw(document["asset"]):
            raise ValueError("Inactive or missing loading curtain")
        library = data.load(module["librarySet"])
        for key in [module["asset"], *library["libraries"]]:
            data.raw(key)
        tables = {item["name"]: item["asset"] for item in library["tables"]}
        rule = data.load(tables["flow"])["value"]
        target = levels[i+1]["asset"] if i+1 < len(levels) else None
        if rule.get("target") != target or row["stage"] != rule["stage"]:
            raise ValueError("Mismatched loading request")
        slots.add(rule["slot"])
        stages.append(dict(asset=row["asset"], document=document["asset"]))
    view = data.load(tables["canvas"])["value"]
    if slots != {view["account"]["slot"]}:
        raise ValueError("Stale profile binding")
    master = data.load(tables["master"])["value"]
    entry_rule = view["novel"]["directions"]["room"]["tutorial"]
    book, = [r for r in master["chapters"] if r["id"] == entry_rule["chapter"]]
    preview = next(q["args"][0] for q in book["rows"] if q["op"] == "ChangeWindowView")
    speech = [(i, q["text"]) for i, q in enumerate(book["rows"], 1) if q["op"] == "Text"][:2]
    voices = [master["voices"][key] for _, key in speech]
    track = view["music"]["tracks"][entry_rule["track"]-1]["asset"]
    for key in (track, *voices):
        data.raw(key)
    stage = view["novel"]["stage"]
    card = stage["id"]
    buttons = {item["op"]: item["id"] for item in stage["items"]}
    steps = []

    def click(key, frames, sample=False):
        signal = "ui.click:"+key
        if signal not in config["runtime"]["input"]:
            raise ValueError("Missing runtime input " + signal)
        steps.append(dict(op="click", id=key, frames=frames, action=signal, sample=sample))

    def cue(index):
        line = master["text"][speech[index][1]][view["locale"]]
        steps.append(dict(op="until", id=card+"-text", expect=line, limit=600, frames=8, sample=True))
        steps.append(dict(op="visible", id=card+"-card", expect=True, frames=1))

    cue(0)
    click(buttons["auto"], 2)
    click(buttons["next"], 2)
    cue(1)
    click(buttons["back"], 2)
    steps.append(dict(op="until", id=card, expect=False, limit=450, frames=60, sample=True))
    steps.append(dict(op="visible", id="flow-canvas", expect=False))
    for conceal in (True, False):
        click(view["panels"]["hide"], 2, not conceal)
        for key in view["panels"]["groups"]:
            steps.append(dict(op="class", id=key, name="hud-concealed", expect=conceal, frames=0))
    for menu in view["menus"]:
        steps.append(dict(op="visible", id=menu["id"], expect=False, frames=0))
    channels = {key: view["mixer"]["channels"][key] for key in ("voice", "music")}
    observe = dict(actor=view["actor"]["node"], sky=view["skyViews"]["selector"], channels=channels)
    nodes = {n["id"]: n["components"] for n in level["nodes"]}
    graph = data.load(nodes[observe["actor"]]["azure.animator"]["data"]["asset"])
    rest = view["actor"]["phases"]["rest"]["state"]
    clip, = [s["clip"] for s in graph["states"] if s["name"] == rest]
    plan = dict(preview=view["skyViews"]["targets"][preview], song=track, voices=voices, state=rest, idle=clip,
                sky=nodes[observe["sky"]]["azure.lighting-selector"]["data"]["index"],
                chapter=book["id"], cursor=speech[1][0], slot=view["account"]["slot"])
    font = Path(__file__).resolve().parents[3]/"assets_public"/"fonts"/"LatoLatin-Regular.ttf"
    spec = dict(project=str(entry), canvas=tables["canvas"], font=str(font), clock="20270309122000",
                width=width, stages=stages, expected=None, steps=steps, observe=observe)
    return spec, plan, data.hashes

def verify(project, binary, runtime):
    def digest(file):
        return sha256(file.read_bytes()).hexdigest()

    spec, plan, hashes = prepare(project, 1280)
    stamp = digest(project/"unity-import.json")
    process = subprocess.run([str(binary)], input=json.dumps(spec).encode(), cwd=runtime, timeout=125,
                             env=dict(os.environ, PATH=str(runtime)+os.pathsep+os.environ["PATH"]),
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if process.returncode:
        raise ValueError("Entry probe failed "+(process.stdout+process.stderr).decode("utf8","replace")[-1100:])
    row = json.loads(process.stdout.splitlines()[-1])
    validate_activations(spec["stages"], row["activations"])
    samples = [s["sample"] for s in row["steps"] if "sample" in s]
    try:
        validate_samples(plan, samples)
    except ValueError as error:
        raise ValueError(str(error)+" "+json.dumps(samples)) from error
    payload = row["payload"]
    route = dict(payload[8])["route/"+plan["chapter"]]
    cursor = [int(n) for n in route.split(",")]
    if (not row["active"] or row["slot"] != plan["slot"] or len(row["steps"]) != len(spec["steps"])
            or cursor != list(range(1, plan["cursor"]+1)) or plan["chapter"] in dict(payload[3])
            or dict(payload[6])["playlist/asset"] != plan["song"] or stamp != digest(project/"unity-import.json")):
        raise ValueError("Unverified checkpoint or package changed during the run")
    # Keep source dialogue and profile contents out of the durable trace.
    for step in row["steps"]:
        if isinstance(step.get("value"), str):
            step["value"] = sha256(step["value"].encode()).hexdigest()
    return dict(manifest=stamp, executable=digest(binary), resources=hashes, chapter=plan["chapter"],
                cursor=cursor[-1], actions=sum(len(s["actions"]) for s in row["steps"]),
                revision=payload[1], stages=row["activations"], steps=row["steps"], active=row["active"])


def audit(project, binary, result):
    """Verify a saved trace against the mounted package without another scene loading run."""
    spec, plan, hashes = prepare(project, 1280)
    if (result["manifest"] != sha256((project/"unity-import.json").read_bytes()).hexdigest()
            or result["executable"] != sha256(binary.read_bytes()).hexdigest() or result["resources"] != hashes
            or result["chapter"] != plan["chapter"] or result["cursor"] != plan["cursor"]
            or not result["active"] or result["revision"] <= 0):
        raise ValueError("Entry evidence does not match this binary and package")
    validate_activations(spec["stages"], result["stages"])
    actions, samples = 0, []
    for cmd, row in zip(spec["steps"], result["steps"], strict=True):
        expected = cmd.get("expect")
        if isinstance(expected, str):
            expected = sha256(expected.encode()).hexdigest()
        if (row["op"] != cmd["op"] or row["id"] != cmd["id"] or row.get("value") != expected
                or ("sample" in row) != cmd.get("sample", False)):
            raise ValueError("Unexpected step or result " + cmd["id"])
        if "action" in cmd:
            actions += 1
            if row["actions"] != [cmd["action"]]:
                raise ValueError("Unexpected UI action " + cmd["id"])
        elif row["actions"]:
            raise ValueError("Unsolicited UI action")
        if "sample" in row:
            samples.append(row["sample"])
    if actions != result["actions"]:
        raise ValueError("Mismatched action count")
    validate_samples(plan, samples)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("project", "binary"):
        parser.add_argument(arg, type=lambda p: Path(p).resolve(strict=True))
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--runtime", type=lambda p: Path(p).resolve(strict=True))
    mode.add_argument("--report", type=lambda p: Path(p).resolve(strict=True))
    args = parser.parse_args()
    result = read(args.report) if args.report else verify(args.project, args.binary, args.runtime)
    audit(args.project, args.binary, result)
    if args.report:
        print("Verified", len(result["stages"]), "stages and", len(result["steps"]), "steps")
    else:
        print(json.dumps(result, ensure_ascii=False, indent=2))

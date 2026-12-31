"""Replay a fresh entry to the mounted room controller with simulated host I/O."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re

from catalog_evidence import HERE, RUNTIME, execute, literal, read


def read_snapshot(archive, manifest_hash):
    """Read prior script and scene inputs in memory. Unchanged media can stay in the live package."""
    import zipfile

    with zipfile.ZipFile(archive) as source:
        names = source.namelist()
        if len(names) != len(set(names)) or sum(v.file_size for v in source.infolist()) > 128 * 1024 * 1024:
            raise ValueError("Ambiguous or oversized capture snapshot")
        raw = source.read("project/unity-import.json")
        if sha256(raw).hexdigest() != manifest_hash:
            raise ValueError("Capture snapshot manifest mismatch")
        expected = json.loads(raw)["outputs"]
        files = {"unity-import.json": raw}
        for path in names:
            if not path.startswith("project/") or path == "project/unity-import.json":
                continue
            key = path[len("project/"):]
            data = source.read(path)
            if expected.get(key) != sha256(data).hexdigest():
                raise ValueError("Unexpected capture snapshot payload " + path)
            files[key] = data
        return files


class Package:
    def __init__(self, assets, outputs, snapshot=None):
        self.assets = assets.resolve(strict=True)
        self.outputs = outputs
        self.hashes = {}
        self.snapshot = snapshot or {}

    def raw(self, uri):
        if not re.fullmatch(r"assets:/[a-zA-Z0-9_-]+\.[a-z0-9]+", uri):
            raise ValueError("Invalid asset reference " + uri)
        key = "assets/" + uri[8:]
        if key in self.snapshot:
            raw = self.snapshot[key]
        else:
            path = (self.assets / uri[8:]).resolve(strict=True)
            if path.parent != self.assets or path.name != uri[8:] or not path.is_file():
                raise ValueError("External asset reference " + uri)
            raw = path.read_bytes()
        digest = sha256(raw).hexdigest()
        if self.outputs.get(key) != digest:
            raise ValueError("Unexpected asset digest for " + uri)
        self.hashes[uri] = digest
        return raw

    def load(self, uri):
        return json.loads(self.raw(uri))


def mounted_sources(fetch, order, root, allowed):
    """The package determines order. Only verified repository code is executed."""
    if len(order) != len(set(order)) or set(order) != allowed.keys():
        raise ValueError("Unexpected library inventory")
    chunks = []
    for uri in order:
        code = "\n".join((root / (name + ".lua")).read_text("utf8") for name in allowed[uri])
        if fetch(uri).replace(b"\r\n", b"\n") != code.encode("utf8"):
            raise ValueError("Published controller differs from local source " + uri)
        chunks.append("do\n" + code + "\nend\n")
    return "".join(chunks)


def node_inputs(nodes):
    result, owners = {}, []
    for node in nodes:
        if node["id"] in result:
            raise ValueError("Duplicate node " + node["id"])
        groups = result[node["id"]] = {}
        for name, item in node["components"].items():
            if name == "azure.script" and item["data"].get("enabled"):
                owners.append(node)
            groups[name] = {key: v for key, v in item["data"].items()
                            if isinstance(v, (str, float, int))
                            or name == "azure.transform" and key in ("rotation", "translation")}
    if len(owners) != 1:
        raise ValueError("Expected one active controller owner")
    return result, owners[0]


def observed_mix(channels, samples):
    def live(track):
        return (track["enabled"] and track["playing"] and track["position"] > 0
                and not track["muted"] and track["target"] > 0)

    voice, music = ([s[channels[k]] for s in samples] for k in ("voice", "music"))
    if (len(samples) != 3 or not all(map(live, voice[:2])) or voice[-1]["enabled"]
            or voice[-1]["playing"] or voice[-1]["position"] != 0):
        raise ValueError("Expected two voice samples and release on return")
    positions = [item["position"] for item in music]
    if not all(map(live, music)) or not positions[0] < positions[1] < positions[2]:
        raise ValueError("Expected uninterrupted music across tutorial exit")
    return dict(voice=[v["position"] for v in voice], music=positions)


def arrival_pose(actor, graph, master, offer):
    """Resolve the mounted controller's chapter offer independently of the recorded clips."""
    if type(offer) is not int or not 0 <= offer <= len(master["chapters"]):
        raise ValueError("Unknown chapter offer on return")

    def clip(phase):
        state = actor["phases"].get(phase, {}).get("state")
        matches = [s.get("clip") for s in graph["states"] if state and s["name"] == state]
        if len(matches) != 1 or type(matches[0]) is not int:
            raise ValueError("Missing or ambiguous arrival animation for " + phase)
        return matches[0]

    rest = clip("rest")
    if offer:
        return rest, clip("invite"), master["chapters"][offer - 1]["id"]
    return rest, rest, None


def observed_clips(actor, rest, samples, *, returning=None):
    def body(state):
        row, = [a for a in state["animations"] if a["node"] == actor]
        point, = [x for x in row["samples"] if x["clip"] == row["clip"]]
        return row["clip"], point["time"]

    clips, times = zip(*map(body, samples))
    target = rest if returning is None else returning
    if (len(clips) != 4 or clips[0] != rest or clips[1] in (rest, target) or clips[2:] != (target, target)
            or not 0 <= times[2] < times[3] < float("inf")):
        raise ValueError("Expected a story animation and the moving controller pose on return")
    return list(clips)


def recorded_save(prefix, project_id, slot, expected, archive=None):
    """Read the exact save bytes from a named receipt or the original isolated directory."""
    if not re.fullmatch(r"[a-zA-Z0-9_-]+", slot):
        raise ValueError("Invalid save slot")
    key = f"save-{slot}.json"
    if archive is None:
        path = prefix.parent / "captures" / ("project-" + project_id.encode().hex()) / key
    else:
        if archive != f"{prefix.name}-result-{slot}.json":
            raise ValueError("Unexpected save archive")
        path = prefix.with_name(archive)
    raw = path.read_bytes()
    if expected != {key: sha256(raw).hexdigest()}:
        raise ValueError("Unexpected test save")
    return json.loads(raw)["payload"]


def recording(prefix, manifest_hash, project_id, data, level, view, master, replay):
    """Bind native observations to the exact publication, source dialogue, media and isolated save."""
    from entry_evidence import verify as verify_entry

    def file(tag):
        return prefix.with_name(prefix.name + "-" + tag)

    def load(tag):
        return read(file(tag + ".json"))

    summary, integrity = load("summary"), load("integrity")
    if (summary["status"] or summary["before"] or summary["uiWarnings"] or integrity["changed"]
            or not integrity["savesUnchanged"]
            or summary["project"] != manifest_hash):
        raise ValueError("Stale or contaminated first-run evidence")
    files = {Path(k).name: v for k, v in integrity["before"].items()}
    if files["AzurePlayer.exe"] != summary["exe"] or files["unity-import.json"] != summary["project"]:
        raise ValueError("Launch inputs do not match the recording")
    steps, results, runtime = load("steps")["steps"], load("validation"), load("runtime")
    log = file("player.log").read_text("utf8", errors="replace")
    report = verify_entry(data.load("assets:/project-data-manifest.json"), steps, results, runtime, log)
    observations = list(zip(steps, results["steps"]))
    ids = {n["id"] for n in level["nodes"]}
    actual = {n["id"] for n in runtime["nodes"]}
    if not ids <= actual or len(actual) != len(runtime["nodes"]):
        raise ValueError("Missing or duplicate native node")
    report["extraNodes"] = sorted(actual - ids)
    report["steps"] = len(observations)
    controls = {item["op"]: item["id"] for item in view["novel"]["stage"]["items"]}
    expected = [controls[k] for k in ("auto", "next", "back")] + [view["panels"]["hide"]]*2
    accepted = [res["value"]["clicked"] for op, res in observations if op["op"] == "input"]
    if expected != accepted:
        raise ValueError("Wrong first-run controls")

    def queries(name):
        return [json.loads(res["value"]) for op, res in observations
                if op["op"] == "query" and op["name"] == "game." + name]

    actor = view["actor"]
    body, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(body["components"]["azure.animator"]["data"]["asset"])
    report["positions"] = observed_mix(view["mixer"]["channels"], queries("audioMix"))
    guide = view["novel"]["directions"]["room"]["tutorial"]
    book, = [item for item in master["chapters"] if item["id"] == guide["chapter"]]
    speech = [(i, row["text"]) for i, row in enumerate(book["rows"], 1) if row["op"] == "Text"][:2]
    music = view["music"]["tracks"][guide["track"]-1]["asset"]
    media = [music, *(master["voices"][key] for _, key in speech)]
    cursor = 0
    for i, uri in enumerate(media):
        data.raw(uri)
        action = "Streaming" if i == 0 else "Decoded"
        line = re.search(action + r" source: [^\r\n]*[/\\]" + re.escape(uri[8:]) + r"(?=\r?\n|$)", log[cursor:])
        if not line:
            raise ValueError("Missing or out-of-order playback for " + uri)
        cursor += line.end()
    report["assets"] = media
    if log.count(music[8:]) != 1:
        raise ValueError("Opening track was restarted")
    marks = [row["value"]["label"] for op, row in observations if op["op"] == "screenshot"]
    if marks != [prefix.name + "-" + tag for tag in ("tutorial", "room", "concealed")]:
        raise ValueError("Incomplete image sequence")
    for tag in ("tutorial", "room", "concealed"):
        if sha256(file(tag + ".png").read_bytes()).hexdigest() != summary["views"][tag]["sha256"]:
            raise ValueError("Capture digest mismatch")
    payload = recorded_save(prefix, project_id, view["account"]["slot"], summary["after"],
                            integrity.get("saveArchive"))
    route = dict(payload[8])["route/" + book["id"]]
    cursor = [int(n) for n in route.split(",")]
    if (cursor != list(range(1, speech[-1][0]+1)) or book["id"] in dict(payload[3])
            or dict(payload[6])["playlist/asset"] != music or payload[2][0] != 1):
        raise ValueError("Preview must checkpoint the second line without marking the chapter complete")
    clock = dict(payload[8]).get("login/stamp")
    observed = replay(clock)
    rest, returning, invitation = arrival_pose(actor, graph, master, observed["offer"])
    report["clips"] = observed_clips(actor["node"], rest, queries("state"), returning=returning)
    report["invitation"] = invitation
    report.update(chapter=book["id"], cursor=cursor[-1], manifest=summary["project"], player=summary["exe"])
    return report, payload, observed


def local_source(order, raw, commit, allowed):
    if commit is None:
        return mounted_sources(raw, order, RUNTIME, allowed)
    # Allow historical evidence to be reviewed while the shared source tree advances.
    import io
    import subprocess
    import zipfile

    if not re.fullmatch("[0-9a-f]{9,40}", commit):
        raise ValueError("Expected a trusted local commit id")
    # Old evidence predates the move to the shared runtime library.
    folder = RUNTIME
    if not subprocess.check_output(["git", "ls-tree", "--name-only", commit, "--", "."], cwd=folder):
        folder = HERE.parents[2] / "tools/importers/unity"
    archive = subprocess.check_output(["git", "archive", "--format=zip", commit, "--", "*.lua"], cwd=folder)
    with zipfile.ZipFile(io.BytesIO(archive)) as files:
        return mounted_sources(raw, order, zipfile.Path(files), allowed)


def stylesheets(data, markup):
    from xml.etree.ElementTree import fromstring

    header = re.match(r"\s*<rml>\s*(<head>.*?</head>)", markup, re.DOTALL)
    if not header:
        raise ValueError("Missing mounted UI header")
    names = [element.get("href", "") for element in fromstring(header[1]).findall("link")
             if element.get("type") == "text/rcss"]
    if not names or len(names) != len(set(names)) or any(not name.endswith(".rcss") for name in names):
        raise ValueError("Invalid mounted UI stylesheet list")
    return "\n".join(data.raw("assets:/" + name).decode("utf8") for name in names)


def invitation_media(data, hud, view):
    guide = view["guide"]
    actor = view["actor"]
    markup = data.raw(hud["asset"]).decode("utf8")
    css = stylesheets(data, markup)
    root = guide["id"]
    if (root not in view["panels"]["groups"] or "invite" not in actor["phases"]
            or "#"+actor["trigger"]+".invite{" not in css or "invite" not in actor["areas"]
            or markup.count('id="'+guide["image"]+'"') != 1
            or not re.search('id="'+re.escape(root)+r'"[^>]*style="display:none"', markup)):
        raise ValueError("Unbound invitation image or input area")
    result = {}
    for kind in ("normal", "special"):
        track = guide["loops"][kind]
        media = set()
        previous = -1
        for frame, style, uri in track["steps"]:
            if not previous < frame < track["frames"] or "#"+root+"."+style+" #" not in css:
                raise ValueError("Missing or unordered guide frame")
            previous = frame
            if uri not in media:
                data.raw(uri)
                media.add(uri)
        if track["steps"][0][0] != 0 or track["steps"][-1][2] != guide[kind]:
            raise ValueError("Incomplete guide loop")
        result[kind] = dict(frames=track["frames"], poses=len(track["steps"]), sprites=len(media))
    return result


def calendar_replay(master, raw, run):
    plan = master["episodes"]["calendar"]
    timer, recurring = plan["countdown"], plan["anniversary"]
    entries = [*plan["ordered"], dict(index=timer["index"], mode="timer")]
    result = {}
    for entry in entries:
        book = master["chapters"][entry["index"]-1]
        lines = [row["text"] for row in book["rows"] if row["op"] == "Text"]
        for key in lines:
            raw(master["voices"][key])
        if not lines or book["id"] in result:
            raise ValueError("Empty or duplicate calendar story")
        report = result[book["id"]] = dict(mode=entry["mode"], lines=len(lines), locales=[])
        for tag in master["languages"]:
            case = dict(index=entry["index"], mode=entry["mode"], language=tag, after=entry.get("after", 0))
            if entry.get("annual"):
                year = recurring["reference"]
                case["save"] = run(dict(form=True, language=tag, after=0, stamp=year+"0102090000"))
                case["stamp"] = str(int(year)+1)+recurring["fallback"]+"090000"
            elif "period" in entry:
                case["stamp"] = entry["period"][0]+"100000"
            else:
                case["stamp"] = timer["arm"]
            observed = run(case)
            if observed != dict(lines=len(lines), auto=True, recorded=True):
                raise ValueError("Incomplete calendar capture for " + book["id"] + "/" + tag)
            report["locales"].append(tag)
    return result


def window_result(result, choices, chapters, voices, price):
    """Check catalog selection and story progress independently of purchase policy."""
    expected = {"selected": choices, "purchases": choices if price else 0, "debited": price,
                "finished": chapters, "restored": chapters, "voices": voices}
    if min(choices, chapters, voices) < 1 or price < 0 or result != expected:
        raise ValueError("Unexpected window story selections, debits or dialogue")
    return result


def verify(project, library, prefix=None, commit=None, windows=False, events=False, snapshot=None,
           speech=False, animator=None, activity=None):
    if snapshot:
        if not prefix or not commit:
            raise ValueError("A snapshot requires a native receipt and source commit")
        expected = read(prefix.with_name(prefix.name + "-summary.json"))["project"]
        files = read_snapshot(snapshot, expected)
        raw = files["unity-import.json"]
        entry = files["entry.azureproject"]
    else:
        files = {}
        raw = (project / "unity-import.json").read_bytes()
        entry = (project / "entry.azureproject").read_bytes()
    manifest = json.loads(raw)
    if manifest["outputs"].get("entry.azureproject") != sha256(entry).hexdigest():
        raise ValueError("Entry project digest mismatch")
    data = Package(project / "assets", manifest["outputs"], files)
    flow = data.load("assets:/runtime-adapters.azluadata")["sceneFlow"]
    last = flow["levels"][-1]
    level = data.load(last["asset"])
    if (last["stage"] != "content" or last["name"] != flow["activation"][-1]
            or level["unitySource"]["name"] != last["name"]):
        raise ValueError("Missing content stage")
    nodes, owner = node_inputs(level["nodes"])
    hud = owner["components"]["azure.game-ui"]["data"]
    if not hud["enabled"] or b'id="flow-canvas"' not in data.raw(hud["asset"]):
        raise ValueError("Missing entry curtain")
    mount = owner["components"]["azure.script"]["data"]
    libs = data.load(mount["librarySet"])
    sources = ("unity_music", "unity_timers", "unity_panels", "runtime_progress", "runtime_preferences",
               "unity_account", "runtime_journal", "unity_desk", "runtime_mixer", "unity_inventory",
               "runtime_equipment", "runtime_scenery", "runtime_actor", "runtime_novel", "unity_dialogue",
               "runtime_scene_flow", "unity_controls")
    companions = {"runtime_mixer": ("runtime_score",),
                  "runtime_novel": ("runtime_episodes", "runtime_special", "runtime_conversation",
                                    "runtime_direction", "runtime_scenario_effects")}
    canvas_uri, = [q["asset"] for q in libs["tables"] if q["name"] == "canvas"]
    binding = data.load(canvas_uri)["value"]["actor"]
    companions["runtime_actor"] = tuple("runtime_"+service for key, service in (
        ("departures", "departures"), ("cycle", "activities")) if binding.get(key))
    allowed = {"assets:/" + k.replace("_", "-") + ".lua": (k, *companions.get(k, ())) for k in sources}
    if mount["asset"] != "assets:/unity-controls.lua":
        raise ValueError("Unexpected controller entry")
    script = local_source([*libs["libraries"], mount["asset"]], data.raw, commit, allowed)
    names = [row["name"] for row in libs["tables"]]
    if sorted(names) != ["canvas", "flow", "master"]:
        raise ValueError("Incomplete or ambiguous data tables")
    code = "datasets={}\n"
    tables = {}
    for row in libs["tables"]:
        value = tables[row["name"]] = data.load(row["asset"])["value"]
        code += "datasets[" + literal(row["name"]) + "]=(function() return " + literal(value) + " end)()\n"
    clips = {v["asset"]: v["seconds"] for v in data.load("assets:/master-index.json")["audio"].values()}
    code += "local data=(function() return " + literal(nodes) + " end)()\n"
    code += "local clips=" + literal(clips) + "\nlocal owner=" + literal(owner["id"]) + "\n"
    before, after = (HERE / "replay_arrival.lua").read_text("utf8").split("-- INSERT MOUNTED SOURCES")

    def replay_opening(clock=None, saved=None):
        seed = "local arrivalClock=" + literal(clock) + "\nlocal saved=" + literal(saved) + "\n"
        return execute(library, code + seed + before + script + after)

    report = dict(verifiedPublishedScripts=True, source=commit or "workspace", host="Lua/controller",
                  libraries=len(libs["libraries"]), nodes=len(nodes), hashes=data.hashes)
    if prefix:
        native, saved, observed = recording(prefix, sha256(raw).hexdigest(), json.loads(entry)["id"],
                                             data, level, tables["canvas"], tables["master"], replay_opening)
        report.update(native=native, results=observed,
                      restart=replay_opening(dict(saved[8]).get("login/stamp"), saved))
    else:
        report["results"] = replay_opening()
    if windows:
        actions = (HERE / "replay_window_story.lua").read_text("utf8")
        report["windowStories"] = {}
        if tables["canvas"].get("guide"):
            report["invitation"] = invitation_media(data, hud, tables["canvas"])
        guide = tables["canvas"]["novel"]
        master = tables["master"]
        books = [master["chapters"][i-1] for i in guide["signals"]["scenery"]]
        count = sum(r["op"] == "Text" for book in books for r in book["rows"])
        for book in books:
            for row in book["rows"]:
                if row["op"] == "Text":
                    data.raw(master["voices"][row["text"]])
        offers = guide["windowStories"]
        prices = {row["key"]: row["access"]["price"] for row in master["environments"] if row["key"] in offers}
        if prices.keys() != offers.keys() or any(price <= 0 for price in prices.values()):
            raise ValueError("Missing window unlock price")
        amount = sum(prices.values())
        full = tables["canvas"]["account"].get("catalogAccess") == "all"
        if full:
            report["windowPurchaseControl"] = {}
        for tag in master["languages"]:
            seed = "local language=" + literal(tag) + "\n"
            result = execute(library, code + seed + before + script + actions)
            report["windowStories"][tag] = window_result(result, len(offers), len(books), count, 0 if full else amount)
            if full:
                # Each execution has its own Lua state and wallet. Keep the mounted tables intact.
                control = "datasets.canvas.account.catalogAccess=nil\n"
                result = execute(library, code + seed + control + before + script + actions)
                report["windowPurchaseControl"][tag] = window_result(result, len(offers), len(books), count, amount)
    if events:
        route = (HERE / "replay_calendar.lua").read_text("utf8")

        def observe(case):
            seed = "local case=" + literal(case) + "\n"
            return execute(library, code + seed + before + script + route)

        from calendar_prop_evidence import calendar_props
        report["calendarProps"] = calendar_props(data, level, tables["canvas"], tables["master"])
        report["calendar"] = calendar_replay(tables["master"], data.raw, observe)
    if speech:
        from speech_evidence import interactions, replay, timer
        report["speech"] = replay(data, level, tables, library, code + before + script)
        if tables["master"].get("motionAudio"):
            report["interactions"] = interactions(data, level, tables, library, code + before + script)
        if tables["master"].get("timerSpeech"):
            report["timerSpeech"] = timer(data, tables, library, code + before + script)
    if activity:
        from speech_evidence import activity_replay
        report["activity"] = activity_replay(data, level, tables, library, code + before + script, activity)
        if tables["canvas"]["actor"].get("cycle"):
            from speech_evidence import activity_cycle
            report["cycle"] = activity_cycle(data, level, tables, library, code + before + script, activity)
        if tables["canvas"]["actor"].get("departures"):
            from speech_evidence import departures
            report["departures"] = departures(data, level, tables, library, code + before + script, activity)
    if animator:
        from speech_evidence import poses, timed
        report["animator"] = timed(data, level, tables, library, code + before + script, animator)
        report["poses"] = poses(data, level, tables, library, code + before + script, animator)
        from companion_evidence import verify as companions
        report["companions"] = companions(data, level, tables, library, code + before + script, animator)
        from timeline_evidence import verify as continuous
        report["timeline"] = continuous(data, level, tables, library, code + before + script, animator)
        if tables["canvas"]["actor"].get("objectPoses"):
            from surface_evidence import verify as surfaces
            report["surfaces"] = surfaces(data, level, tables, library, code + before + script, animator)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path, help="Trusted engine Lua shared library")
    parser.add_argument("--native", type=Path, help="Native capture path before the -summary.json suffix")
    parser.add_argument("--source-commit", help="Trusted local source revision at the time of publication")
    parser.add_argument("--windows", action="store_true", help="Check window stories under the published access policy and normal purchase rules")
    parser.add_argument("--events", action="store_true", help="Replay source calendar triggers in each locale")
    parser.add_argument("--snapshot", type=Path, help="Prior input archive tied to the native capture")
    parser.add_argument("--speech", action="store_true", help="Replay imported motion events and verify voice assets")
    parser.add_argument("--animator", type=Path, help="Trusted AnimationReplayProbe executable")
    parser.add_argument("--activity", type=Path, help="Run both clocks and weighted actions on the native Animator")
    args = parser.parse_args()
    print(json.dumps(verify(args.project, args.lua, args.native, args.source_commit,
                            args.windows, args.events, args.snapshot, args.speech, args.animator,
                            args.activity), indent=2))

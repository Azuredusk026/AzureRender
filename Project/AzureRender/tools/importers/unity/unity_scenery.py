"""Join an imported environment catalog to serialized scene roots and native sky patches."""
from __future__ import annotations

from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
import re

from unity_source import external, local, write_json


def profile(options, folder):
    """A sparse rendering profile may describe presentation, never ownership or progression."""
    filename = options["scenery"]["profile"]
    if not isinstance(filename, str) or Path(filename).name != filename or not filename.endswith(".json"):
        raise ValueError("Expected a local sky profile")
    path = (folder / filename).resolve()
    if path.parent != folder.resolve() or not path.is_file() or path.stat().st_size > 1024 * 1024:
        raise ValueError("Expected a bounded sky profile")
    raw = path.read_bytes()
    data = json.loads(raw.decode("utf-8-sig"))
    master = options["master"]
    entries = [item for item in master["environments"] if "window" in item]
    names = sorted(item["key"] for item in entries)
    if (not names or len({k.casefold() for k in names}) != len(names)
            or len({row["window"] for row in entries}) != len(names)
            or sorted(x["name"] for x in data["entries"]) != names):
        raise ValueError("Native profile and master window keys must be in bijection")
    times = {k.casefold(): k for k in options["residentLighting"]}
    periods = {key: times[key.casefold()] for key in names if key.casefold() in times}
    if len(times) != len(periods) or data["initial"] not in periods:
        raise ValueError("Unbound lighting period or invalid initial sky")
    for story in master.get("chapters", []):
        for cue in story["rows"]:
            if cue["op"] == "ChangeWindowView" and cue["args"][0] not in names:
                raise ValueError("Unknown window cue " + cue["args"][0])
    return {"profile": data, "sha256": sha256(raw).hexdigest(), "periods": periods}


def roots(compiler, spec):
    labels = {row["name"]: "_" + row["name"].casefold() for row in spec["entries"]}
    matches = []
    for key, doc in compiler.docs.items():
        if doc.kind != "MonoBehaviour" or len(doc.data) < len(labels):
            continue
        fields = {k.casefold(): v for k, v in doc.data.items() if k.startswith("_")}
        if all(name in fields and isinstance(fields[name], dict) for name in labels.values()):
            matches.append((key, {k: local(fields[name]) for k, name in labels.items()}))
    if len(matches) != 1:
        raise ValueError("Expected exactly one complete scene window binding")
    service, rows = matches[0]
    if len(set(rows.values())) != len(rows) or not set(rows.values()) <= compiler.objects.keys():
        raise ValueError("Expected one separate GameObject per window")
    for item in spec["entries"]:
        name = item["name"]
        root = compiler.objects[rows[name]].data["m_Name"]
        if item.get("activeNodes") or any(root not in p for p in item.get("activeSubtrees", [])):
            raise ValueError("Unexpected renderer subtree for " + name)
    return service, rows


def schedule(markers, sequence, field, duration):
    result = []
    for item in markers:
        time = float(item["m_Time"])
        key = int(item[field])
        if not 0 <= time <= 86400 or not 0 <= key < len(sequence):
            raise ValueError("Invalid timeline event")
        result.append([time, sequence[key]])
    result.sort(key=lambda pair: pair[0])
    if not result:
        raise ValueError("No timeline events")
    seconds = duration or result[-1][0]
    if not isfinite(seconds) or not 0 < seconds <= 86400 or seconds < result[-1][0]:
        raise ValueError("Invalid timeline duration")
    return {"duration": seconds, "marks": result}


def _timeline(project, rule, sequence):
    path = (project.root / rule["timeline"]).resolve(strict=True)
    if path.suffix != ".playable" or not path.is_relative_to(project.assets):
        raise ValueError("Expected a local Unity Timeline")
    docs = project.objects(path)
    times = [obj.data for obj in docs.values() if "m_MarkerTrack" in obj.data]
    if len(times) != 1:
        raise ValueError("Expected one marker track")
    source = times[0]
    track = docs[local(source["m_MarkerTrack"])].data
    if int(track["m_Muted"]) or track["m_Clips"]:
        raise ValueError("Expected an active marker-only timeline")
    markers = []
    for ref in track["m_Markers"]["m_Objects"]:
        doc = external(project, ref, "MonoBehaviour") if "guid" in ref else docs[local(ref)]
        markers.append(doc.data)
    duration = float(source["m_FixedDuration"]) if int(source["m_DurationMode"]) else None
    return schedule(markers, sequence, rule["field"], duration)


def sequence_options(project, options):
    if not options or not options.get("scenery"):
        return options
    rules = options["scenery"].get("markers", {})
    entries = [r for r in options["master"]["environments"] if r.get("sequence")]
    if set(rules) != {r["key"] for r in entries}:
        raise ValueError("No matching schedule for audio sequence")
    sequences = {r["key"]: _timeline(project, rules[r["key"]], r["sequence"]) for r in entries}
    return dict(options, sequences=sequences)


def _material(project, ref):
    guid = ref["guid"]
    if guid.startswith("0000000000000000") and guid not in project.paths:
        return {"builtIn": local(ref)}
    obj = external(project, ref, "Material")
    shader = obj.data["m_Shader"]
    source = {"asset": project.relative(obj.path), "fileID": local(ref), "shader": shader,
              "name": obj.data["m_Name"], "properties": obj.data.get("m_SavedProperties", {})}
    if shader.get("guid") in project.paths:
        path = project.resolve(shader)
        source["shaderAsset"] = project.relative(path)
        if path.suffix == ".shader":
            match = re.search(rb'\bShader\s+"([^"]+)"', project.read(path)[:8192])
            if match:
                source["shaderName"] = match[1].decode("utf8")
    return source


def _particle(src):
    data = {k: v for k, v in src.items() if not k.startswith("m_") and not k.endswith("Module")}
    data["modules"] = {k: v for k, v in src.items() if k.endswith("Module") and int(v.get("enabled", 0))}
    return data


def _collect(compiler, root, meshes, surfaces):
    queue = [compiler.owners[root]]
    seen, renderers = set(), []
    while queue:
        node = queue.pop()
        if node in seen:
            raise ValueError("Cyclic window hierarchy")
        seen.add(node)
        owner = local(compiler.transforms[node].data["m_GameObject"])
        parts = compiler.components.get(owner, {})
        queue.extend(reversed(compiler.children.get(node, [])))
        for kind in ("MeshRenderer", "SkinnedMeshRenderer", "ParticleSystemRenderer"):
            for obj in parts.get(kind, []):
                data = obj.data
                draw = {"type": kind, "object": owner, "transform": node, "renderer": obj.source_id,
                        "name": compiler.objects[owner].data["m_Name"], "materials": [],
                        "nodes": sorted(meshes.get(node, [])), "enabled": bool(int(data.get("m_Enabled", 1)))}
                if kind == "ParticleSystemRenderer":
                    emitter, = parts["ParticleSystem"]
                    draw.update(emitter=emitter.source_id, particle=_particle(emitter.data),
                                mode=int(data["m_RenderMode"]))
                geometry = parts.get("MeshFilter", [obj])[0].data.get("m_Mesh")
                if geometry:
                    draw["mesh"] = geometry
                for ref in data.get("m_Materials", []):
                    if local(ref) == "0":
                        draw["materials"].append(None)
                        continue
                    k = ref.get("guid", "") + ":" + local(ref)
                    if k not in surfaces:
                        surfaces[k] = _material(compiler.project, ref)
                    draw["materials"].append(k)
                renderers.append(draw)
    return renderers


def publish_scenery(compiler, bindings, options, config_dir, mount):
    if not options or not options.get("scenery"):
        return None
    if not mount or not options.get("residentLighting") or "skyViews" in options:
        raise ValueError("Window service requires a mounted resident Canvas without prebound views")
    info = profile(options, config_dir)
    spec, rules = info["profile"], options["scenery"]
    service, references = roots(compiler, spec)
    meshes = {}
    for b in bindings:
        meshes.setdefault(b.get("transform"), set()).add(b["node"])
    surfaces, windows, sequences = {}, {}, options["sequences"]
    for row in options["master"]["environments"]:
        if "window" not in row:
            continue
        key = row["key"]
        root = references[key]
        item = {f: row[f] for f in ("id", "window", "loop", "sequence") if f in row}
        item.update(gameObject=root, name=compiler.objects[root].data["m_Name"],
                    renderers=_collect(compiler, root, meshes, surfaces))
        windows[key] = item
    if "surfaces" in rules:
        from unity_window_surfaces import plan_surfaces
        options["windowSurfaces"] = plan_surfaces(compiler.project, windows, surfaces, rules["surfaces"])
    if "images" in rules:
        from unity_window_images import plan_window_images
        options["windowImages"] = plan_window_images(compiler.project, windows, surfaces, rules["images"])
    if "particles" in rules:
        from unity_window_particles import plan_particles
        options["windowParticles"] = plan_particles(compiler.project, windows, surfaces, sequences, rules["particles"])
    assets = compiler.output
    path = assets / "window-sources.json"
    write_json(path, {"schemaVersion": 1, "component": service, "windows": windows,
                      "materials": surfaces, "timelines": sequences, "skyProfile": info["sha256"]})
    table = assets / mount["table"].removeprefix("assets:/")
    canvas = json.loads(table.read_bytes())
    canvas["value"]["scenery"] = {"periods": info["periods"], "sequences": sequences}
    write_json(table, canvas)
    options["skyViews"] = spec
    draws = [item for window in windows.values() for item in window["renderers"]]
    return {"source": "assets:/" + path.name, "sha256": sha256(path.read_bytes()).hexdigest(),
            "profile": rules["profile"], "profileSha256": info["sha256"], "windows": len(windows),
            "materials": len(surfaces), "renderers": len(draws), "emitters": sum("particle" in d for d in draws),
            "markers": sum(len(x["marks"]) for x in sequences.values())}

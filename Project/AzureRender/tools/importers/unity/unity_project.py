"""Export a generic Unity project scene, audio and ScriptableObject index."""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import tempfile
from pathlib import Path

from unity_source import Project, local, write_json
from unity_ui_text import localization_table
from unity_music import music_options
from unity_timers import timer_options
from unity_catalog import compile_catalog
from unity_mixer import mixer_options


_SCENE_GUID = re.compile(r"guid:\s*([0-9a-fA-F]{32})")
_AUDIO_EXTENSIONS = {".ogg", ".wav", ".mp3", ".aiff", ".flac", ".m4a"}


def publish_settings(package, config, previous=None, *, validate_only=False):
    """Write an opt-in ProjectSettings layer without claiming editor-owned files."""
    if "projectSettings" not in config:
        return None
    values = config["projectSettings"]
    if not isinstance(values, dict) or len(values) > 1024:
        raise ValueError("Expected projectSettings to be a bounded object")
    for key, value in values.items():
        if (not re.fullmatch(r"(?:render|runtime|input)\.[A-Za-z0-9_.-]+", key)
                or len(key) > 256 or type(value) not in (bool, int, float, str)
                or (isinstance(value, str) and len(value.encode("utf-8")) > 65536)):
            raise ValueError(f"Invalid project setting: {key!r}")
    raw = (json.dumps({"schemaVersion": 1, "values": values}, ensure_ascii=False, indent=2,
                      allow_nan=False) + "\n").encode("utf-8")
    if len(raw) > 2 * 1024 * 1024:
        raise ValueError("Project settings exceed the native size limit")
    key = "config/engine-settings.json"
    target = package / key
    if target.is_symlink() or target.parent.is_symlink() or target.resolve().parent != package.resolve() / "config":
        raise ValueError("Project settings must stay in the package")
    if target.exists():
        prior = (previous or {}).get("projectSettings", {})
        if (prior.get("path") != key or not target.is_file() or target.stat().st_size > 2 * 1024 * 1024
                or prior.get("sha256") != hashlib.sha256(target.read_bytes()).hexdigest()):
            raise ValueError("Refusing to overwrite unmanaged or locally modified project settings")
    if not validate_only:
        target.parent.mkdir(exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as handle:
            staging = Path(handle.name)
        try:
            staging.write_bytes(raw)
            staging.replace(target)
        finally:
            staging.unlink(missing_ok=True)
        return {"path": key, "sha256": hashlib.sha256(raw).hexdigest()}


def _safe(value):
    if isinstance(value, dict):
        return {str(key): _safe(item) for key, item in value.items()}
    if isinstance(value, list):
        return [_safe(item) for item in value]
    if isinstance(value, (str, int, float, bool)) or value is None:
        return value
    return str(value)


def _role(path):
    text = path.as_posix().casefold()
    if any(token in text for token in ("voice", "vo/", "/vo_", "dialogue", "speech")):
        return "voice"
    if any(token in text for token in ("ambient", "environment", "amb_")):
        return "ambient"
    if any(token in text for token in ("music", "bgm", "theme", "playlist")):
        return "music"
    return "sfx"


def _scene_order(project, scenes):
    settings = project.root / "ProjectSettings" / "EditorBuildSettings.asset"
    if not settings.is_file():
        return scenes
    text = settings.read_text(encoding="utf-8-sig", errors="replace")
    guid_to_path = {guid.lower(): path for guid, path in project.paths.items()}
    ordered = []
    for guid in _SCENE_GUID.findall(text):
        path = guid_to_path.get(guid.lower())
        if path is not None and path.suffix.casefold() == ".unity" and path not in ordered:
            ordered.append(path)
    ordered.extend(path for path in scenes if path not in ordered)
    return ordered


def _guid_for(project, path):
    meta = path.with_suffix(path.suffix + ".meta")
    match = _SCENE_GUID.search(project.read(meta).decode("utf-8-sig"))
    return match[1].lower() if match else None


def _scenes(project):
    paths = sorted((path for path in project.assets.rglob("*.unity") if path.is_file()),
                   key=lambda path: path.as_posix().casefold())
    result = []
    for index, path in enumerate(_scene_order(project, paths)):
        result.append({"buildIndex": index, "name": path.stem,
                       "source": project.relative(path), "guid": _guid_for(project, path),
                       "project": "assets:/scenes/" + path.stem + ".azureproject"})
    return result


def _audio(project):
    rows = []
    for guid, path in sorted(project.paths.items(), key=lambda item: item[1].as_posix().casefold()):
        if path.suffix.casefold() not in _AUDIO_EXTENSIONS or not path.is_file():
            continue
        rows.append({"guid": guid.lower(), "source": project.relative(path), "name": path.stem,
                     "extension": path.suffix.casefold().lstrip("."), "bytes": path.stat().st_size,
                     "role": _role(path)})
    return rows


def _master_data(project):
    rows = []
    paths = sorted((path for path in project.assets.rglob("*.asset") if path.is_file()
                    and "masterdata" in path.as_posix().casefold()),
                   key=lambda path: path.as_posix().casefold())
    for path in paths:
        documents = project.objects(path)
        objects = [{"fileID": obj.source_id, "type": obj.kind, "data": _safe(obj.data)}
                   for obj in documents.values() if not obj.stripped]
        rows.append({"source": project.relative(path), "guid": _guid_for(project, path),
                     "name": path.stem, "objects": objects,
                     "sha256": hashlib.sha256(project.read(path)).hexdigest()})
    return rows


def presentation_options(project, config, output, value=None):
    """Resolve master data once for both a full export and a package refresh."""
    options = config.get("uiPresentation")
    spec = config.get("masterCatalog")
    if not spec and (not options or not any(k in options for k in ("locale", "music", "timers", "reading", "imageSets"))):
        return options
    options = options or {}
    master = value["masterData"] if value is not None else _master_data(project)
    if "locale" in options or "reading" in options:
        options = dict(options, strings=localization_table(master))
    from unity_ui_catalog import extra_options
    options = extra_options(project, master, options)
    options = music_options(project, master, output, options)
    options = timer_options(project, master, output, options)
    if spec is not None:
        value = value if value is not None else {"masterData": master, "audio": _audio(project)}
        report = compile_catalog(project, value, spec, output)
        dataset = json.loads((output / report["table"].removeprefix("assets:/")).read_bytes())["value"]
        options = dict(options, master=dataset, masterCatalog={"table": report["table"], "index": "assets:/master-index.json",
                                               "counts": report["counts"]})
    from unity_directions import direction_options
    from unity_scenery import sequence_options
    from unity_scenario_effects import scenario_effect_options
    options = direction_options(project, mixer_options(sequence_options(project, options)),
                                report["audio"] if spec is not None else None, output)
    from unity_sprite_sequence import guide_options
    return guide_options(project, scenario_effect_options(project, output, options))


def export_project_data(source, output):
    """Write deterministic `.azluadata` tables and a versioned project manifest."""
    project = source if isinstance(source, Project) else Project(source)
    scenes, audio, master_data = _scenes(project), _audio(project), _master_data(project)
    transitions = [{"index": index, "from": scenes[index]["name"],
                    "to": scenes[index + 1]["name"], "trigger": "next"}
                   for index in range(max(0, len(scenes) - 1))]
    value = {"scenes": scenes, "transitions": transitions,
             "audio": audio, "masterData": master_data}
    output = Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    table = output / "project-data.azluadata"
    write_json(table, {"schemaVersion": 1, "value": value})
    manifest = {"schemaVersion": 1, "kind": "AzureRender.UnityProjectData",
                "source": str(project.root),
                "tables": [{"name": "projectData", "asset": "assets:/project-data.azluadata"}],
                "scenes": scenes, "transitions": transitions,
                "startupScene": scenes[0]["name"] if scenes else None,
                "audioCount": len(audio), "masterDataCount": len(master_data),
                "transitionCount": len(transitions),
                "table": table.name}
    write_json(output / "project-data-manifest.json", manifest)
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = export_project_data(args.project, args.output)
    print(json.dumps({"scenes": len(result["scenes"]), "audio": result["audioCount"],
                      "masterData": result["masterDataCount"], "output": str(args.output)},
                     ensure_ascii=False))


if __name__ == "__main__":
    main()

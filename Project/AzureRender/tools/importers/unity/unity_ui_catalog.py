"""Connect optional status sprites and local bilingual reading views to Canvas menus."""
from collections import defaultdict

from unity_source import external


def _records(master, name):
    groups = [o["data"]["Items"] for row in master if row.get("name") == name
              for o in row["objects"] if "Items" in o["data"]]
    if len(groups) != 1 or not isinstance(groups[0], list):
        raise ValueError("Expected one named master collection")
    return groups[0]


def _captions(source, table):
    if source not in table:
        raise ValueError("Missing local text for " + source)
    row = table[source]
    english, chinese = row.get("en", ""), row.get("zh-Hans", "")
    result = {"en": english or chinese, "zh-Hans": chinese or english}
    if not all(isinstance(v, str) and v.strip() for v in result.values()):
        raise ValueError("Empty local text for " + source)
    return {key: value.replace("\\n", "\n").strip() for key, value in result.items()}


def reading_views(master, spec, strings):
    """Select plain text only. No original script commands run in this view."""
    groups = _records(master, spec["groups"])
    entries = _records(master, spec["entries"])
    lines = defaultdict(list)
    for entry in entries:
        if (entry.get("Command") == spec["command"] and entry.get("LocalizationID") not in ("", "0", None)):
            lines[entry["ScenarioGroupID"]].append(entry["LocalizationID"])
    result = {}
    for name, categories in spec["categories"].items():
        chapters = []
        for group in groups:
            if (group["Scenario"] not in categories or int(group["UnlockLevel"]) > spec["level"]
                    or group["UnlockStoryEpisode"] != "None" or group["ContentType"] != "None"
                    or group["PlayTiming"] != "None"):
                continue
            records = lines.get(group["ID"])
            if not records:
                continue
            chapters.append({"title": _captions(group["TitleLocalizationID"], strings),
                             "subtitle": _captions(group["SubtitleLocalizationID"], strings),
                             "lines": [_captions(k, strings) for k in records]})
        if not chapters:
            raise ValueError("Empty reading category " + name)
        result[name] = chapters
    return result


def extra_options(project, master, options):
    if "reading" in options:
        options = dict(options, chapters=reading_views(master, options["reading"], options["strings"]))
    spec = options.get("imageSets")
    if not spec:
        return options
    catalog = external(project, spec["catalog"], "MonoBehaviour")
    rows = catalog.data[spec["collection"]]
    choices = []
    if len(set(spec["choices"])) != len(spec["choices"]):
        raise ValueError("Duplicate catalog selection")
    for identity in spec["choices"]:
        match = [row for row in rows if row[spec["index"]] == identity]
        if len(match) != 1:
            raise ValueError("Expected a single catalog entry")
        choices.append({key: match[0][field] for key, field in spec["fields"].items()})
    return dict(options, imageChoices=choices)


def catalog_sprites(canvas):
    spec = canvas.options.get("imageSets")
    if not spec:
        return {}, []
    if not callable(canvas.resolver):
        raise ValueError("Status icons require a sprite resolver")
    sprites = []
    for row in canvas.options["imageChoices"]:
        images = {k: canvas.resolver(source) for k, source in row.items()}
        if not images or not all(images.values()):
            raise ValueError("Missing status image")
        sprites.append(images)
    if type(spec.get("initial")) is not int or not 1 <= spec["initial"] <= len(sprites):
        raise ValueError("Invalid initial status")
    initial = sprites[spec["initial"] - 1]
    targets = {**spec["fixed"], **spec["fields"]}
    if (len(targets) != len(spec["fixed"]) + len(spec["fields"])
            or any(field not in initial for field in spec["fixed"].values())):
        raise ValueError("Ambiguous status target")
    return ({key: initial[field] for key, field in spec["fixed"].items()} | initial), sprites


def bind_catalog(canvas, view, ids, require):
    spec = canvas.options.get("imageSets")
    if not spec:
        return
    images = {row["id"] for row in canvas.controls
              if row.get("texture") or row.get("graphic", {}).get("texture")} & ids
    groups = [{require(key, images) + "-graphic": "assets:/" + src for key, src in group.items()}
              for group in canvas.status_images]
    for key in spec["fixed"]:
        require(key, images)
    view["imageSets"] = {"initial": spec["initial"], "choices": groups}


def reading_body(canvas, panel, name, key):
    if "story" in canvas.options:
        spec = canvas.options["story"]
        panel.update(types=spec["categories"][name], level=spec["levelTitle"])
    else:
        panel["chapters"] = canvas.options["chapters"][name]
    canvas.css.extend([
        f"#{key}-heading,#{key}-text,#{key}-counter{{display:block;width:100%;box-sizing:border-box;}}",
        f"#{key}-heading{{margin-top:0.4vw;font-size:1.12vw;line-height:1.64vw;"
        "color:#d4dbfe;white-space:normal;word-break:break-word;}",
        f"#{key}-text{{height:8.3vw;margin-top:0.5vw;font-size:1.13vw;line-height:1.63vw;"
        "white-space:pre-wrap;word-break:break-word;overflow:auto;}",
        f"#{key}-counter{{height:1.7vw;line-height:1.7vw;font-size:0.96vw;text-align:center;color:#c1bde3;}}",
    ])
    return "".join(f'<div id="{key}-{prop}" class="unity-localized"></div>'
                   for prop in ("heading", "text", "counter"))

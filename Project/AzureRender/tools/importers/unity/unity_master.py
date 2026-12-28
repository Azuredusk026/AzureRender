"""Typed ScriptableObject tables and non-executable C# enum identities."""
from __future__ import annotations

from hashlib import sha256
from pathlib import Path
import re


def number(value, context, minimum=0, maximum=2**31-1):
    if not re.fullmatch(r"-?[0-9]+", str(value)) or not minimum <= int(value) <= maximum:
        raise ValueError(f"Invalid {context} integer {value!r}")
    return int(value)


def enum_members(text, name):
    """Read literal and implicit integral members. Never evaluate C# expressions."""
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    declarations = re.findall(r"\benum\s+" + re.escape(name) + r"\b\s*(?::\s*\w+\s*)?\{([^{}]*)}", text)
    if len(declarations) != 1:
        raise ValueError("Expected a unique enum " + name)
    body = re.sub(r"\[[^][]*\]", "", declarations[0])
    result, names, last = {}, {}, -1
    for item in body.rstrip().removesuffix(",").split(","):
        member = re.fullmatch(r"\s*(\w+)\s*(?:=\s*(-?(?:0[xX][a-fA-F0-9]+|\d+)|[A-Za-z_]\w*))?\s*", item)
        if not member:
            raise ValueError("Unsupported enum member in " + name + ": " + item)
        key, literal = member.groups()
        if literal in names and key not in names:
            last = names[key] = names[literal]
            continue
        last = last + 1 if literal is None else int(literal, 16 if "x" in literal.lower() else 10)
        if last in result or key in names or not -(2**31) <= last < 2**31:
            raise ValueError("Invalid or ambiguous enum member " + key)
        result[last] = key
        names[key] = last
    return result


def unique(rows, field, kind):
    result = {}
    for row in rows:
        key = row.get(field)
        if key is None or key == "" or key in result:
            raise ValueError(f"Missing or duplicate {kind}.{field}: {key}")
        result[key] = row
    return result


def access(rule):
    kind, arg = rule["ConditionsType"], str(rule.get("Arg1", ""))
    if kind == "None" or (kind == "Scenario" and arg == "None"):
        return {"kind": "free"}
    if kind == "Scenario" and arg not in ("", "0"):
        return {"kind": "story", "chapter": arg}
    if kind == "PointPurchase":
        return {"kind": "purchase", "price": number(arg, "price", 1)}
    raise ValueError("Unsupported unlock condition " + kind + ": " + arg)


class MasterIndex:
    """Resolve named table selectors, retaining stable ids, source hashes and row order."""
    def __init__(self, project, master, spec):
        if type(spec.get("schemaVersion")) is not int or spec["schemaVersion"] != 1:
            raise ValueError("Expected catalog schemaVersion 1")
        self.project, self.spec = project, spec
        self.masters = unique(master, "name", "master")
        self.inputs = {}
        self.enums = {}
        for key, (source, name) in spec.get("enums", {}).items():
            path = project.root / source
            if Path(source).is_absolute() or path.suffix != ".cs" or ".." in Path(source).parts:
                raise ValueError("Expected a project-relative enum source")
            raw = project.read(path)
            self.inputs[project.relative(path)] = sha256(raw).hexdigest()
            self.enums[key] = enum_members(raw.decode("utf-8-sig"), name)

    def read(self, key):
        name, _, field = self.spec["tables"][key].partition(".")
        if name not in self.masters:
            raise ValueError("Missing master " + name)
        master = self.masters[name]
        if "source" in master:
            self.inputs[master["source"]] = master["sha256"]
        records = [o["data"] for o in master["objects"] if not field or field in o["data"]]
        if len(records) != 1:
            raise ValueError("Expected exactly one source for " + key)
        return records[0][field] if field else records[0]

    def symbol(self, key, value):
        code = number(value, key, -(2**31))
        if code not in self.enums[key]:
            raise ValueError(f"Unknown {key} enumerator {code}")
        return self.enums[key][code]

    def rows(self, name, field):
        rows = self.read(name)
        seen = set()
        for row in rows:
            code = number(row[field], name)
            if code in seen:
                raise ValueError(f"Duplicate {name} id {code}")
            seen.add(code)
            yield {"id": code, "key": self.symbol(name, code)}, row

    def gated(self, name, field, conditions):
        rules = unique(self.read(conditions), "ItemType", conditions)
        for item, row in self.rows(name, field):
            key = item["key"]
            if key not in rules:
                raise ValueError("No unlock condition for " + key)
            rule = rules.pop(key)
            item["access"] = access(rule)
            item["mobileRestricted"] = bool(number(rule.get("IsMobileDemoUserLockedTarget", 0), key, 0, 1))
            if "UnlockExpire" in rule:
                item["expire"] = rule["UnlockExpire"]
            yield item, row
        if rules:
            raise ValueError(f"Orphaned {conditions} rules: {sorted(rules)}")

    def inventory(self):
        slots = [dict(item, label=row["CategoryNameLocalizeID"])
                 for item, row in self.rows("slots", "CategoryType")]
        models, skins = [], []
        by_slot = unique(slots, "id", "slots")
        for item, row in self.rows("models", "ModelType"):
            slot = number(row["CategoryType"], "slot")
            if slot not in by_slot:
                raise ValueError(f"Unknown slot {slot}")
            models.append(dict(item, slot=slot))
        by_model = unique(models, "id", "models")
        for item, row in self.gated("skins", "SkinType", "skinAccess"):
            model = number(row["ModelType"], "model")
            if model not in by_model:
                raise ValueError(f"Unknown model {model}")
            slot = by_model[model]["slot"]
            default = bool(number(row["IsCategoryDefault"], "default", 0, 1))
            if default:
                if "initial" in by_slot[slot]:
                    raise ValueError(f"Duplicate default skin in slot {slot}")
                by_slot[slot]["initial"] = item["key"]
            colors = [[float(row[k][c]) for c in "rgba"] for k in ("IconColor1", "IconColor2") if k in row]
            if any(not 0 <= c <= 1 for color in colors for c in color):
                raise ValueError("Invalid skin swatch")
            thumb = row.get("Thumbnail", {})
            skins.append(dict(item, model=model, slot=slot, default=default, colors=colors,
                              thumbnail=thumb.get("guid", ""), fileID=str(thumb.get("fileID", 0))))
        return {"slots": slots, "models": models, "skins": skins}

    def sounds(self, clips, table, field):
        result = []
        for item, row in self.rows(table, field):
            guid = str(row["AudioClip"].get("guid", "")).lower()
            if guid not in clips:
                raise ValueError(f"Unresolved AudioClip in {table}: {guid}")
            result.append(dict(item, guid=guid, asset=clips[guid]["asset"], seconds=clips[guid]["seconds"]))
        return result

    def environment(self, clips):
        sounds = self.sounds(clips, "ambient", "AmbientSound")
        sound_map = unique(sounds, "key", "ambient")
        windows = {k: v for v, k in self.enums["windows"].items()}
        sequences = self.spec.get("sequences", {})
        entries, loops, events = [], [], []
        for item, row in self.gated("environments", "EnvironmentType", "environmentAccess"):
            name = item["key"]
            item.update(label=row["NameLocalizeID"], order=number(row.get("SortOrder", 0), "sort", -(2**31)))
            if name in windows:
                item["window"] = windows.pop(name)
            if name in sequences:
                sequence = sequences[name]
                if not isinstance(sequence, list) or not sequence or any(k not in sound_map for k in sequence):
                    raise ValueError("Invalid sound sequence for " + name)
                item["sequence"] = list(sequence)
                events.extend(sound_map[k] for k in sequence)
            elif name in sound_map:
                item["loop"] = name
                loops.append(sound_map[name])
            elif "window" not in item:
                raise ValueError("Missing view and sound for " + name)
            entries.append(item)
        if windows or set(sequences) - {v["key"] for v in entries}:
            raise ValueError("Orphaned window or sequence")
        if set(sound_map) != {row["key"] for row in loops + events}:
            raise ValueError("Unmapped ambient audio")
        return {"environments": entries, "loops": loops, "events": events}

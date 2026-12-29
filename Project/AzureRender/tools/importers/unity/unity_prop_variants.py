"""Resolve probability pools and mesh/material replacements on animated prop components."""
import re

from unity_costume import _body
from unity_launch import _code
from unity_master import enum_members, number
from unity_source import external, local


def _one(rows, label):
    items = list(rows)
    if len(items) != 1:
        raise ValueError("Expected one prop " + label)
    return items[0]


def _pool(code, kind, regular, rare):
    body = _body(code.replace("boolChangeKind(", "voidChangeKind("), "ChangeKind")
    body = body.replace("UnityEngine.Random.", "Random.")
    threshold, field = _one(re.findall(r"float(\w+)=[\w.]+\.LeaveChairData\.(\w+);", body), "chance")
    text = body.split(".LeaveChairData." + field + ";", 1)[1]
    fallback = re.fullmatch(
        r"float(\w+)=Random\.Range\(0f,100f\);List<"+kind+r">(\w+)=\(\("+rare+
        r"\.Count!=0&&\1<="+threshold+r"\)\?"+rare+":"+regular+r"\);if\(\2\.Count==0\)\{\2=\(\("+
        regular+r"\.Count!=0&&\1<="+threshold+r"\)\?"+regular+":"+rare+
        r"\);\}if\(\2\.Count==0\)\{return(?:false)?;\}(?:returnTry)?ApplyKind\(Lotteriea\.Select\(\(IReadOnlyList<"+
        kind+r">\)\2\)\);", text)
    if not fallback and not re.fullmatch(
            r"List<"+kind+r">(\w+)=\(\(!\(Random\.Range\(0f,100f\)<="+threshold+r"\)\)\?"+regular+
            ":"+rare+r"\);int(\w+)=Random\.Range\(0,\1.Count\);ApplyKind\(\1\[\2\]\);", text):
        raise ValueError("Unsupported prop lottery")
    return field, bool(fallback)


def _bindings(code, kind, owner, item):
    record = kind+"Record"
    method, key = _one(re.findall(r"(?:void|bool)((?:Try)?ApplyKind)\("+kind+r"(\w+)\)\{", code), "mesh switch")
    text = _body(code.replace("bool"+method+"(", "void"+method+"("), method, kind+key)
    getter = owner + ".Get" + record + "(" + key + ")"
    if text.startswith("if((("+owner+"!=null)?"+getter+":null)==null){returnfalse;}"):
        if not re.fullmatch(r"\w+="+key+r";returntrue;", text.split("}", 1)[1]):
            raise ValueError("Unexpected prop variant setter")
        return [], {}
    guard = "(("+owner+"!=null)?"+getter+":null);if("+item+"==null){returnfalse;}"
    prefix = record+item+"="
    if text.startswith(prefix+guard):
        text = text[len(prefix+guard):].removesuffix("returntrue;")
    elif text.startswith(prefix+getter+";"):
        text = text[len(prefix+getter)+1:]
    else:
        raise ValueError("Expected a prop master lookup")
    pairs, defaults = [], {}

    def attr(expr, column):
        if direct := re.fullmatch(item+r"\.(\w+)", expr):
            return direct[1]
        other = re.fullmatch(r"\("+item+r"\.(\w+)!=null\)\?"+item+r"\.\1:"+item+r"\.(\w+)", expr)
        if not other or other[1] in defaults or other[2] not in {pair[column] for pair in pairs}:
            raise ValueError("Unsupported conditional replacement")
        defaults[other[1]] = other[2]
        return other[1]

    while text:
        if pair := re.match(r"(\w+)\.sharedMesh="+item+r"\.(\w+);(\w+)\.sharedMaterial="+item+r"\.(\w+);", text):
            pairs.append((pair[1], pair[3], pair[2], pair[4]))
        elif pair := re.match(r"ApplyMesh\((\w+),(\w+),([^,;]+),([^,;]+)\);", text):
            args = r"MeshFilter(\w+),Renderer(\w+),Mesh(\w+),Material(\w+)"
            f, r, m, t = _one(re.findall(r"voidApplyMesh\("+args+r"\)\{", code), "mesh helper")
            helper = _body(code, "ApplyMesh", args)
            if (len({f, r, m, t}) != 4 or helper != "if("+f+"!=null){"+f+".sharedMesh="+m+";}if("+r+
                    "!=null&&"+t+"!=null){"+r+".sharedMaterial="+t+";}"):
                raise ValueError("Unexpected prop mesh helper")
            pairs.append((pair[1], pair[2], attr(pair[3], 2), attr(pair[4], 3)))
        else:
            raise ValueError("Unexpected prop mesh assignment")
        text = text[pair.end():]
    if not pairs or any(len({q[i] for q in pairs}) != len(pairs) for i in (0, 1)):
        raise ValueError("Incomplete mesh/material pairs")
    return pairs, defaults


def kind_schema(script):
    code = _code(script)
    kind, key = _one(re.findall(r"foreach\((\w+Kind)(\w+)inFastEnum\.GetValues<\1>\(\)\)\{", code), "iteration")
    category = kind.removesuffix("Kind")
    rarity = category+"Rarity"
    row, owner, regular, rare = _one(re.findall(
        kind+r"Record(\w+)=(\w+)\.Get"+kind+r"Record\("+key+r"\);if\(\1!=null\)\{switch\(\1\.Rarity\)\{case"+
        rarity+r"\.Normal:(\w+)\.Add\("+key+r"\);break;case"+rarity+r"\.Rare:(\w+)\.Add\("+key+r"\);break;}}",
        code), "rarity switch")
    if regular == rare:
        raise ValueError("Overlapping rarity groups")
    chance, fallback = _pool(code, kind, regular, rare)
    bindings, defaults = _bindings(code, kind, owner, row)
    return dict(category=category, master=owner, chance=chance, fallback=fallback, bindings=bindings,
                defaults=defaults, keys={i: v for i, v in enum_members(script, kind).items() if v != "None"},
                rarity=enum_members(script, rarity))


def read_kinds(schema, rows):
    lookup, result = {}, []
    for row in rows:
        key = number(row["Key"], "prop variant")
        if key in lookup:
            raise ValueError("Duplicate prop variant")
        lookup[key] = row["Value"]
    if not lookup or lookup.keys() != schema["keys"].keys():
        raise ValueError("Prop master disagrees with enum")
    for key, name in schema["keys"].items():
        fields = lookup[key]
        rarity = schema["rarity"].get(number(fields["Rarity"], "prop rarity"))
        if rarity not in ("Normal", "Rare"):
            raise ValueError("Unexpected prop rarity")
        refs = {}
        for pair in schema["bindings"]:
            for field in pair[2:]:
                ref = fields.get(field)
                if local(ref) == "0" and field in schema["defaults"]:
                    ref = refs[schema["defaults"][field]]
                if local(ref) == "0" or not ref.get("guid"):
                    raise ValueError("Missing prop reference " + field)
                refs[field] = ref
        result.append(dict(id=key, name=name, rare=rarity == "Rare", refs=refs))
    if not schema["fallback"] and len({row["rare"] for row in result}) != 2:
        raise ValueError("Empty prop pool without fallback")
    return result


def expand(cells, replacements):
    members = set().union(*cells)
    if not members or cells[0] or not replacements or 1 + (len(cells)-1)*len(replacements) > 32:
        raise ValueError("Invalid prop variant count")
    result = [[]]
    for mapping in replacements:
        if mapping.keys() != members or len(set(mapping.values())) != len(mapping):
            raise ValueError("Missing or overlapping prop replacements")
        result.extend(sorted(mapping[key] for key in cell) for cell in cells[1:])
    return result


def bind(assembly, rig, doc, child, plan, cells, parts):
    """Use the scene's own MeshFilter and Renderer on each active, animated transform."""
    from unity_equipment_assets import material_key
    from unity_material import material_slot
    from unity_mesh import Model

    compiler = assembly.compiler
    schema = kind_schema(child)
    master = external(compiler.project, doc[schema["master"]], "MonoBehaviour")
    styles = read_kinds(schema, master.data["_records"]["m_list"])
    motions = plan["variants"]
    if motions.keys() not in ({""}, {row["name"] for row in styles}):
        raise ValueError("Prop kinds disagree with motion switch")
    joints = {}
    for mesh, renderer, source, material in schema["bindings"]:
        mesh_row, surface_row = (_one(parts(assembly, doc[key]), key) for key in (mesh, renderer))
        joint = mesh_row["meshNode"]
        if (mesh_row["node"] != rig.patch["host"] or mesh_row is not surface_row or joint in joints
                or "mesh" not in rig.model["nodes"][joint]):
            raise ValueError("Inconsistent component targets for prop replacement")
        joints[joint] = source, material
    if joints and joints.keys() != set().union(*cells):
        raise ValueError("Prop replacement and visibility targets disagree")
    replacements = []
    for i, style in enumerate(styles):
        refs = style.pop("refs")
        style["motion"] = motions.get(style["name"], motions.get(""))
        style["offset"] = (len(cells)-1)*i if joints else 0
        mapping = {}
        for joint, (source, material) in joints.items():
            ref = refs[material]
            identity = material_key(ref)
            if not (compiler.output / ("material-" + identity + ".azurematerial")).is_file():
                material_slot(compiler, Model(), ref, 0)
            mapping[joint] = rig.place(joint, refs[source], identity)
        replacements.append(mapping)
    variants = dict(category=schema["category"], chance=schema["chance"], styles=styles, stride=len(cells)-1)
    return (expand(cells, replacements) if joints else cells), variants

"""Read-only Unity inventory and line-delimited compiler events for the editor."""
import argparse
import json
from pathlib import Path
import re
import sys

from unity_liltoon import material_source
from unity_shaderlab import saved_properties
from unity_source import HEADER, Project, asset_directories

_URP = re.compile(r"(?:Hidden/)?(?:Universal Render Pipeline|Universal RP|URP)/.+", re.I)
_EXTENSIONS = {".unity", ".prefab", ".mat", ".controller", ".anim"}


def material_label(project, obj):
    toon = material_source(project, obj)
    if toon:
        return "lilToon · " + toon[0]["name"]
    urp = saved_properties(project, obj, _URP)
    if urp:
        return "URP · " + urp[0]["name"]
    # Package shaders are often external to Assets. Report a hint, never claim
    # an exact match from serialized property names alone.
    saved = obj.data.get("m_SavedProperties", {})
    keys = {key for rows in saved.values() if isinstance(rows, list)
            for row in rows if isinstance(row, dict) for key in row}
    return "URP 属性候选" if keys & {"_BaseColor", "_BaseMap"} else "通用材质"


def scan(source, progress):
    progress(.04, "建立 GUID 索引")
    project = Project(source)
    files = sorted(folder / name for folder, names, _, _ in asset_directories(project.assets)
                   for name in names if Path(name).suffix in _EXTENSIONS)
    groups = {key: [] for key in ("scenes", "materials", "animations", "ui")}
    skipped = 0
    for index, path in enumerate(files):
        label = project.relative(path)
        fraction = .15 + .8 * index / len(files)
        if index % max(1, len(files) // 50) == 0:
            progress(fraction, f"{index+1}/{len(files)}  {label}")
        try:
            if path.suffix == ".mat":
                objects = [o for o in project.objects(path).values() if o.kind == "Material"]
                if not objects:
                    raise ValueError("缺少 Material")
                for obj in objects:
                    groups["materials"].append({"path": label, "detail": material_label(project, obj)})
                project.cache.clear()
                continue
            text = project.read(path).decode("utf-8-sig")
            types = [m[1] for m in HEADER.finditer(text)]
            if not types:
                raise ValueError("需要 Unity 文本序列化")
            if path.suffix in (".unity", ".prefab"):
                groups["scenes"].append({"path": label, "detail": "场景" if path.suffix == ".unity" else "预制体"})
                canvases, rects = types.count("223"), types.count("224")
                if canvases or rects:
                    groups["ui"].append({"path": label, "detail": f"{canvases} Canvas · {rects} RectTransform"})
            else:
                groups["animations"].append({"path": label, "detail": "片段" if path.suffix == ".anim" else "控制器"})
        except (ValueError, OSError, TypeError, KeyError, AttributeError) as error:
            skipped += 1
            progress(fraction, f"跳过 {label} · {error}")
    groups["scenes"].sort(key=lambda row: (not row["path"].endswith(".unity"), row["path"]))
    progress(.99, f"检查了 {len(files)} 项，跳过 {skipped} 项")
    return {"root": str(project.root), "groups": groups, "skipped": skipped}


def send(**event):
    print(json.dumps(event, ensure_ascii=False, separators=(",", ":")), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    modes.add_parser("scan").add_argument("project", type=Path)
    # Avoid importing the compiler's numerical backends on the scan path.
    if sys.argv[1:2] == ["compile"]:
        from compile import add_compile_arguments, compile_options
        add_compile_arguments(modes.add_parser("compile"))
    args = parser.parse_args()

    def progress(fraction, message):
        send(progress=fraction, message=message[:4096])

    try:
        if args.mode == "scan":
            result = scan(args.project, progress)
        else:
            report = compile_options(args, progress)
            result = {"scene": report["scene"], "meshes": len(report["bindings"]),
                      "diagnostics": len(report["diagnostics"])}
            progress(.99, f"网格绑定 {result['meshes']} · 诊断 {result['diagnostics']}")
        send(result=result)
    except (OSError, ValueError, IndexError, KeyError, TypeError) as error:
        send(message=str(error)[:4096])
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

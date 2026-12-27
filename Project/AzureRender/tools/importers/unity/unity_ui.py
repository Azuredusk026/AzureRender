"""Generic Unity UGUI to RmlUi document compiler.

The compiler consumes serialized Canvas and RectTransform data directly. It
does not contain project names or scene-specific control glue.
"""
from __future__ import annotations

import html
import json
from pathlib import Path

from unity_source import local, write_json


def _number(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return float(default)


def _vector(value, fields, defaults):
    return [_number(value.get(field), default) for field, default in zip(fields, defaults)]


def _component_kind(obj):
    data = obj.data
    if obj.kind == "Image" or "m_Sprite" in data:
        return "image"
    if obj.kind == "Button" or "m_OnClick" in data or "m_Interactable" in data:
        return "button"
    if obj.kind in ("Text", "TextMeshProUGUI", "TextMeshPro"):
        return "text"
    if "m_text" in data or "m_Text" in data or "m_FontData" in data:
        return "text"
    return None


def _rect_style(rect):
    amin = _vector(rect.get("m_AnchorMin", {}), ("x", "y"), (0, 0))
    amax = _vector(rect.get("m_AnchorMax", {}), ("x", "y"), (0, 0))
    pos = _vector(rect.get("m_AnchoredPosition", {}), ("x", "y"), (0, 0))
    size = _vector(rect.get("m_SizeDelta", {}), ("x", "y"), (100, 40))
    pivot = _vector(rect.get("m_Pivot", {}), ("x", "y"), (0.5, 0.5))
    styles = ["position:absolute"]
    if abs(amax[0] - amin[0]) < 1e-6:
        styles += [f"left:calc({amin[0] * 100:.5f}% + {pos[0]:.3f}px)",
                   f"width:{max(0, size[0]):.3f}px"]
    else:
        styles += [f"left:calc({amin[0] * 100:.5f}% + {pos[0]:.3f}px)",
                   f"right:calc({(1 - amax[0]) * 100:.5f}% - {pos[0]:.3f}px)"]
    if abs(amax[1] - amin[1]) < 1e-6:
        styles += [f"top:calc({(1 - amax[1]) * 100:.5f}% - {pos[1]:.3f}px)",
                   f"height:{max(0, size[1]):.3f}px"]
    else:
        styles += [f"top:calc({(1 - amax[1]) * 100:.5f}% - {pos[1]:.3f}px)",
                   f"bottom:calc({amin[1] * 100:.5f}% + {pos[1]:.3f}px)"]
    return ";".join(styles) + ";", {"anchorMin": amin, "anchorMax": amax,
                                    "anchoredPosition": pos, "sizeDelta": size,
                                    "pivot": pivot}


def _text_value(data):
    value = data.get("m_text", data.get("m_Text", ""))
    return str(value).replace("\\n", "\n")


def _node_markup(key, objects, transforms, components, children, controls, css,
                 inherited_active=True, depth=0):
    tr = transforms[key]
    owner = local(tr.data["m_GameObject"])
    go = objects.get(owner)
    active = inherited_active and go is not None and go.data.get("m_IsActive", "1") != "0"
    if not active:
        return ""
    control_id = "unity-" + owner
    style, rect = _rect_style(tr.data)
    css.append(f"#{control_id}{{{style}}}")
    parts = [item for item in components.get(owner, ())
             if item.data.get("m_Enabled", "1") != "0"]
    kind = next((item for item in (_component_kind(obj) for obj in parts) if item), None)
    data = next((obj.data for obj in parts if _component_kind(obj) == kind), {})
    controls.append({"id": control_id, "source": owner, "name": go.data.get("m_Name", owner),
                     "kind": kind or "container", **rect})
    children_markup = "".join(_node_markup(child, objects, transforms, components, children,
                                             controls, css, active, depth + 1)
                               for child in children.get(key, ()))
    safe_name = html.escape(go.data.get("m_Name", owner), quote=True)
    if kind == "text":
        content = html.escape(_text_value(data))
        return f'<div id="{control_id}" class="unity-text" aria-label="{safe_name}">{content}{children_markup}</div>'
    if kind == "image":
        sprite = data.get("m_Sprite", {})
        source = f'{sprite.get("guid", "")}:{local(sprite)}' if local(sprite) != "0" else ""
        if source:
            return f'<img id="{control_id}" class="unity-image" src="unity://{html.escape(source, quote=True)}" alt="{safe_name}" />{children_markup}'
        return f'<div id="{control_id}" class="unity-image" aria-label="{safe_name}">{children_markup}</div>'
    if kind == "button":
        return f'<button id="{control_id}" class="unity-button" data-unity-source="{owner}">{children_markup or safe_name}</button>'
    return f'<div id="{control_id}" class="unity-container" aria-label="{safe_name}">{children_markup}</div>'


def compile_canvases(docs, output: Path | None = None):
    """Compile every authored Canvas into deterministic RML, RCSS and controls."""
    objects = {key: obj for key, obj in docs.items() if obj.kind == "GameObject"}
    transforms, children, components = {}, {}, {}
    for key, obj in docs.items():
        if obj.kind in ("Transform", "RectTransform"):
            transforms[key] = obj
            children.setdefault(local(obj.data.get("m_Father", {})), []).append(key)
        if "m_GameObject" in obj.data:
            components.setdefault(local(obj.data["m_GameObject"]), []).append(obj)
    canvas_owners = {local(obj.data.get("m_GameObject", {})) for obj in docs.values() if obj.kind == "Canvas"}
    canvas_enabled = {local(obj.data.get("m_GameObject", {})): obj.data.get("m_Enabled", "1") != "0"
                      for obj in docs.values() if obj.kind == "Canvas"}
    roots = [key for key, tr in transforms.items() if local(tr.data.get("m_GameObject", {})) in canvas_owners]
    roots.sort()
    result = []
    for index, root in enumerate(roots):
        owner = local(transforms[root].data["m_GameObject"])
        controls, css = [], ["html,body{width:100%;height:100%;margin:0;padding:0;overflow:hidden}",
                             ".unity-text{white-space:pre-wrap;box-sizing:border-box}",
                             ".unity-image{object-fit:fill;box-sizing:border-box}",
                             ".unity-button{box-sizing:border-box}"]
        body = _node_markup(root, objects, transforms, components, children, controls, css,
                            canvas_enabled.get(owner, True))
        stem = f"unity-canvas-{index:03d}-{owner}"
        descriptor = {"id": owner, "name": objects.get(owner).data.get("m_Name", owner),
                      "rml": f"assets:/{stem}.rml", "rcss": f"assets:/{stem}.rcss",
                      "controls": f"assets:/{stem}.controls.json", "controlCount": len(controls)}
        if output is not None:
            output.mkdir(parents=True, exist_ok=True)
            (output / f"{stem}.rml").write_text(f"<rml><body id=\"{owner}\">{body}</body></rml>\n", encoding="utf-8")
            (output / f"{stem}.rcss").write_text("\n".join(css) + "\n", encoding="utf-8")
            write_json(output / f"{stem}.controls.json", {"schemaVersion": 1, "canvas": owner, "controls": controls})
        result.append(descriptor)
    return result


def is_canvas_transform(obj, canvas_owners, docs):
    """Return whether a RectTransform belongs to a serialized Canvas tree."""
    if obj.kind != "RectTransform":
        return False
    transform_key = next((key for key, value in docs.items() if value is obj), None)
    seen = set()
    while transform_key and transform_key not in seen:
        seen.add(transform_key)
        tr = docs.get(transform_key)
        if tr is None:
            break
        if local(tr.data.get("m_GameObject", {})) in canvas_owners:
            return True
        transform_key = local(tr.data.get("m_Father", {}))
        if transform_key in {"", "0"}:
            break
    return False

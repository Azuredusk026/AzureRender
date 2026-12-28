"""Generic Unity UGUI to RmlUi document compiler.

The compiler consumes serialized Canvas and RectTransform data directly. It
does not contain project names or scene-specific control glue.
"""
from __future__ import annotations

import html
import json
from pathlib import Path

from PIL import Image

from unity_source import local, write_json


def _number(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return float(default)


def _vector(value, fields, defaults):
    return [_number(value.get(field), default) for field, default in zip(fields, defaults)]


def crop_sprite(atlas, sprite):
    """Restore the untrimmed sprite from Unity's bottom-left render rectangle."""
    logical = sprite.get("m_Rect", {})
    render = sprite.get("m_RD", {})
    packed = render.get("textureRect", {})
    if not all(float(packed.get(dim, 0)) > 0 for dim in ("width", "height")):
        packed = None
    rect = packed or logical
    width, height = (round(float(logical.get(k, default)))
                     for k, default in zip(("width", "height"), atlas.size))
    if not (0 < width <= 8192 and 0 < height <= 8192):
        raise ValueError("Invalid Sprite dimensions")
    x, y = (float(rect.get(k, 0)) for k in ("x", "y"))
    right = round(x + float(rect.get("width", width)))
    top = round(y + float(rect.get("height", height)))
    x, y = round(x), round(y)
    if not (0 <= x < right <= atlas.width and 0 <= y < top <= atlas.height):
        raise ValueError("Sprite rectangle outside source texture")
    crop = atlas.crop((x, atlas.height - top, right, atlas.height - y))
    if not packed:
        return crop
    settings = int(render.get("settingsRaw", 0))
    if settings & 1:
        rotation = (settings >> 2) & 15
        transforms = {1: Image.Transpose.FLIP_LEFT_RIGHT, 2: Image.Transpose.FLIP_TOP_BOTTOM,
                      3: Image.Transpose.ROTATE_180, 4: Image.Transpose.ROTATE_90}
        if rotation not in (0, *transforms):
            raise ValueError("Unsupported Sprite packing rotation")
        if rotation:
            crop = crop.transpose(transforms[rotation])
    offset = render.get("textureRectOffset", {})
    left, bottom = (round(float(offset.get(k, 0))) for k in ("x", "y"))
    if left < 0 or bottom < 0 or left + crop.width > width or bottom + crop.height > height:
        raise ValueError("Invalid Sprite trim offset")
    if crop.size == (width, height):
        return crop
    result = Image.new("RGBA", (width, height))
    # Paste straight RGBA once. GameUiRenderer premultiplies before upload.
    result.paste(crop, (left, height - bottom - crop.height))
    return result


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
    # Unity stores anchoredPosition/sizeDelta around the RectTransform pivot.
    # Convert those values to CSS edge offsets so centered and stretched
    # controls retain their authored placement at every viewport size.
    offset_min = [pos[axis] - size[axis] * pivot[axis] for axis in (0, 1)]
    offset_max = [pos[axis] + size[axis] * (1.0 - pivot[axis]) for axis in (0, 1)]
    styles = ["position:absolute"]
    if abs(amax[0] - amin[0]) < 1e-6:
        styles += [f"left:{amin[0] * 100:.5f}%",
                   f"margin-left:{offset_min[0]:.3f}px",
                   f"width:{max(0, size[0]):.3f}px"]
    else:
        styles += [f"left:{amin[0] * 100:.5f}%",
                   f"margin-left:{offset_min[0]:.3f}px",
                   f"right:{(1 - amax[0]) * 100:.5f}%",
                   f"margin-right:{-offset_max[0]:.3f}px"]
    if abs(amax[1] - amin[1]) < 1e-6:
        styles += [f"top:{(1 - amax[1]) * 100:.5f}%",
                   f"margin-top:{-offset_max[1]:.3f}px",
                   f"height:{max(0, size[1]):.3f}px"]
    else:
        styles += [f"top:{(1 - amax[1]) * 100:.5f}%",
                   f"margin-top:{-offset_max[1]:.3f}px",
                   f"bottom:{amin[1] * 100:.5f}%",
                   f"margin-bottom:{offset_min[1]:.3f}px"]
    return ";".join(styles) + ";", {"anchorMin": amin, "anchorMax": amax,
                                    "anchoredPosition": pos, "sizeDelta": size,
                                    "pivot": pivot}


def _text_value(data):
    value = data.get("m_text", data.get("m_Text", ""))
    return str(value).replace("\\n", "\n")


def _color(value, default=(1.0, 1.0, 1.0, 1.0)):
    if not isinstance(value, dict):
        return list(default)
    return [_number(value.get(key), fallback) for key, fallback in
            zip(("r", "g", "b", "a"), default)]


def _css_color(value):
    color = [max(0.0, min(1.0, number)) for number in _color(value)]
    return "rgba({},{},{},{:.5f})".format(*(int(round(channel * 255)) for channel in color[:3]), color[3])


def _append_rule_style(rule, declarations):
    """Add declarations inside the final brace of a generated CSS rule."""
    close = rule.rfind("}")
    if close < 0:
        return rule + declarations
    return rule[:close] + declarations + rule[close:]


def _canvas_group_state(parts):
    """Return the inherited CanvasGroup presentation state for a node."""
    alpha = 1.0
    interactable = True
    blocks_raycasts = True
    for item in parts:
        if item.kind != "CanvasGroup" or item.data.get("m_Enabled", "1") == "0":
            continue
        alpha *= max(0.0, min(1.0, _number(item.data.get("m_Alpha"), 1.0)))
        interactable = interactable and str(item.data.get("m_Interactable", "1")) != "0"
        blocks_raycasts = blocks_raycasts and str(item.data.get("m_BlocksRaycasts", "1")) != "0"
    return alpha, interactable, blocks_raycasts


def _event_count(value):
    if not isinstance(value, dict):
        return 0
    calls = value.get("m_PersistentCalls", value).get("m_Calls", [])
    return len(calls) if isinstance(calls, list) else 0


def _control_metadata(kind, data, control_id=None):
    if kind == "image":
        sprite = data.get("m_Sprite", {})
        ref = {key: sprite.get(key) for key in ("guid", "fileID") if isinstance(sprite, dict) and key in sprite}
        mode = {"0": "simple", "1": "sliced", "2": "tiled", "3": "filled"}.get(
            str(data.get("m_Type", "0")), "simple")
        return {"imageType": mode, "color": _color(data.get("m_Color")),
                "alpha": _color(data.get("m_Color"))[3],
                "preserveAspect": str(data.get("m_PreserveAspect", "0")) == "1",
                "sprite": ref or None,
                "fillAmount": _number(data.get("m_FillAmount"), 1.0),
                "sliceBorder": _vector(data.get("m_Sprite", {}).get("m_Border", {})
                                        if isinstance(data.get("m_Sprite"), dict) else {},
                                        ("x", "y", "z", "w"), (0, 0, 0, 0))}
    if kind == "text":
        alignment = data.get("m_alignment", data.get("m_Alignment", "0"))
        # Unity's TextAnchor enum stores nine positions.  RmlUi's text-align
        # is horizontal, so collapse the vertical component while preserving
        # the intended left/center/right alignment.
        alignment_names = {
            "0": "left", "1": "center", "2": "right",
            "3": "left", "4": "center", "5": "right",
            "6": "left", "7": "center", "8": "right",
            "left": "left", "center": "center", "right": "right",
            "justified": "justify", "flush": "justify", "geometry": "left",
        }
        font = data.get("m_fontAsset", data.get("m_FontData", {}))
        font_ref = {key: font.get(key) for key in ("guid", "fileID") if isinstance(font, dict) and key in font}
        return {"fontSize": _number(data.get("m_fontSize", data.get("m_fontSizeBase")), 14),
                "alignment": alignment_names.get(str(alignment), str(alignment)),
                "font": font_ref or None, "color": _color(data.get("m_color", data.get("m_Color"))),
                "alpha": _color(data.get("m_color", data.get("m_Color")))[3]}
    if kind == "button":
        metadata = {"interactable": str(data.get("m_Interactable", "1")) != "0",
                    "eventCount": _event_count(data.get("m_OnClick", {}))}
        # Every exported button receives a stable data-driven route.  The
        # native host may bind this route to a gameplay action or a scene
        # service without requiring a project-specific script component.
        if control_id:
            metadata["action"] = f"ui.click:{control_id}"
        return metadata
    return {}


def _node_markup(key, objects, transforms, components, children, controls, css,
                 sprite_resolver=None, hidden_name_contains=(), inherited_active=True,
                 inherited_alpha=1.0, inherited_interactable=True,
                 inherited_blocks_raycasts=True, depth=0, root=False):
    tr = transforms[key]
    owner = local(tr.data["m_GameObject"])
    go = objects.get(owner)
    active = inherited_active and go is not None and go.data.get("m_IsActive", "1") != "0"
    name = str(go.data.get("m_Name", "")) if go is not None else ""
    folded_name = name.casefold()
    if any(token and str(token).casefold() in folded_name for token in hidden_name_contains):
        active = False
    if not active:
        return ""
    control_id = "unity-" + owner
    style, rect = _rect_style(tr.data)
    if root:
        # A Canvas RectTransform often serializes a zero-sized local rect.
        # Its RML host owns the viewport, so the root must fill that host.
        style = "position:absolute;left:0;top:0;width:100%;height:100%;"
    css_index = len(css)
    css.append(f"#{control_id}{{{style}}}")
    parts = [item for item in components.get(owner, ())
             if item.data.get("m_Enabled", "1") != "0"]
    group_alpha, group_interactable, group_blocks_raycasts = _canvas_group_state(parts)
    effective_alpha = inherited_alpha * group_alpha
    effective_interactable = inherited_interactable and group_interactable
    effective_blocks_raycasts = inherited_blocks_raycasts and group_blocks_raycasts
    if effective_alpha < 0.99999:
        declarations = f"opacity:{max(0.0, min(1.0, effective_alpha)):.5f};"
        if effective_alpha <= 0.00001 or not effective_blocks_raycasts:
            declarations += "pointer-events:none;"
        css[css_index] = _append_rule_style(css[css_index], declarations)
    kind = next((item for item in (_component_kind(obj) for obj in parts) if item), None)
    data = next((obj.data for obj in parts if _component_kind(obj) == kind), {})
    kind = kind or "container"
    controls.append({"id": control_id, "source": owner, "name": go.data.get("m_Name", owner),
                     "kind": kind, "canvasGroupAlpha": effective_alpha,
                     "canvasGroupInteractable": effective_interactable,
                     "canvasGroupBlocksRaycasts": effective_blocks_raycasts,
                     **rect, **_control_metadata(kind, data, control_id)})
    children_markup = "".join(_node_markup(child, objects, transforms, components, children,
                                             controls, css, sprite_resolver, hidden_name_contains,
                                             active, effective_alpha, effective_interactable,
                                             effective_blocks_raycasts, depth + 1, False)
                               for child in children.get(key, ()))
    safe_name = html.escape(go.data.get("m_Name", owner), quote=True)
    if kind == "text":
        css[css_index] = _append_rule_style(
            css[css_index],
            f"font-size:{max(0, _number(data.get('m_fontSize', data.get('m_fontSizeBase')), 14)):.3f}px;"
            f"text-align:{_control_metadata(kind, data)['alignment']};color:{_css_color(data.get('m_color', data.get('m_Color')))};")
        content = html.escape(_text_value(data))
        return f'<div id="{control_id}" class="unity-text" aria-label="{safe_name}">{content}{children_markup}</div>'
    if kind == "image":
        sprite = data.get("m_Sprite", {})
        meta = _control_metadata(kind, data)
        css[css_index] = _append_rule_style(css[css_index], f"opacity:{meta['alpha']:.5f};")
        attrs = (f' data-unity-image-type="{meta["imageType"]}"'
                 f' data-unity-alpha="{meta["alpha"]:.5f}"')
        src = sprite_resolver(sprite) if sprite_resolver and local(sprite) != "0" else None
        if src:
            return f'<img id="{control_id}" class="unity-image"{attrs} src="{html.escape(src, quote=True)}" alt="{safe_name}" />{children_markup}'
        return f'<div id="{control_id}" class="unity-image"{attrs} aria-label="{safe_name}">{children_markup}</div>'
    if kind == "button":
        metadata = _control_metadata(kind, data, control_id)
        disabled = " disabled" if not metadata["interactable"] or not effective_interactable else ""
        # A Unity button name is an editor label, not authored visible text.
        # Keep empty button shells clickable without leaking internal names into the HUD.
        return (f'<button id="{control_id}" class="unity-button" '
                f'data-unity-source="{owner}" data-action="{metadata["action"]}"{disabled}>'
                f'{children_markup}</button>')
    return f'<div id="{control_id}" class="unity-container" aria-label="{safe_name}">{children_markup}</div>'


def compile_canvases(docs, output: Path | None = None, sprite_resolver=None,
                     hidden_name_contains=()):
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
                             ".unity-text{white-space:pre-wrap;box-sizing:border-box;font-family:LatoLatin}",
                             ".unity-image{box-sizing:border-box;background-color:transparent}",
                             ".unity-container{background-color:transparent}",
                             ".unity-button{box-sizing:border-box;background-color:transparent;border:0;padding:0;font-family:LatoLatin}"]
        body = _node_markup(root, objects, transforms, components, children, controls, css,
                            sprite_resolver, hidden_name_contains,
                            canvas_enabled.get(owner, True), 1.0, True, True, 0, True)
        stem = f"unity-canvas-{index:03d}-{owner}"
        descriptor = {"id": owner, "name": objects.get(owner).data.get("m_Name", owner),
                      "rml": f"assets:/{stem}.rml", "rcss": f"assets:/{stem}.rcss",
                      "controls": f"assets:/{stem}.controls.json", "controlCount": len(controls)}
        if output is not None:
            output.mkdir(parents=True, exist_ok=True)
            # RmlUi resolves a linked RCSS relative to the document. Keeping
            # the link in the generated document makes the asset relocatable
            # and lets the native GameUi host load the complete Canvas output.
            (output / f"{stem}.rml").write_text(
                f"<rml><head><link type=\"text/rcss\" href=\"{stem}.rcss\" /></head>"
                f"<body id=\"{owner}\">{body}</body></rml>\n", encoding="utf-8")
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

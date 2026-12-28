"""Generic Unity UGUI to RmlUi document compiler.

The compiler consumes serialized Canvas and RectTransform data directly. It
does not contain project names or scene-specific control glue.
"""
from __future__ import annotations

import html
import json
from pathlib import Path

from unity_source import local, write_json
from unity_ui_actions import compile_menus
from unity_ui_catalog import catalog_sprites
from unity_ui_layout import CanvasLayout, ordered_children
from unity_ui_text import LocalizedText
from unity_music import music_sprites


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
    if obj.kind == "Button" or "m_OnClick" in data:
        return "button"
    if "m_TextComponent" in data and local(data["m_TextComponent"]) != "0":
        # TMP_InputField stores its backing value alongside a child text renderer.
        return None
    if obj.kind in ("Text", "TextMeshProUGUI", "TextMeshPro"):
        return "text"
    if "m_text" in data or "m_Text" in data or "m_FontData" in data:
        return "text"
    return None


def _text_value(data):
    value = data.get("m_text", data.get("m_Text", ""))
    return str(value).replace("\\n", "\n").rstrip("\u200b")


def _color(value, default=(1.0, 1.0, 1.0, 1.0)):
    if not isinstance(value, dict):
        return list(default)
    return [_number(value.get(key), fallback) for key, fallback in
            zip(("r", "g", "b", "a"), default)]


def _css_color(value, opaque=False):
    color = [round(max(0., min(1., n))*255) for n in _color(value)]
    if opaque:
        color[3] = 255
    return "#" + "".join(f"{channel:02x}" for channel in color)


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
        if "m_HorizontalAlignment" in data:
            alignment = {"1": "left", "2": "center", "4": "right"}.get(str(data["m_HorizontalAlignment"]), "left")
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


class _Canvas:
    def __init__(self, objects, transforms, components, children, layout, resolver, excluded):
        self.objects, self.transforms = objects, transforms
        self.components, self.children = components, children
        self.layout, self.resolver, self.excluded = layout, resolver, excluded
        self.options = layout.config
        self.shared_buttons = {k for item in self.options.get("summaries", {}).values()
                               for k in item.get("buttons", ())}
        self.text = LocalizedText(self.options)
        self.music_icons = music_sprites(self)
        self.initial_images, self.status_images = catalog_sprites(self)
        self.controls = []
        self.css = [
            "html,body{width:100%;height:100%;margin:0;padding:0;overflow:hidden;font-family:LatoLatin}",
            ".unity-text{white-space:nowrap;box-sizing:border-box;pointer-events:none;}",
            ".unity-image,.unity-container{box-sizing:border-box;background-color:transparent;pointer-events:none}",
            ".unity-graphic{position:absolute;left:0;top:0;width:100%;height:100%;pointer-events:none}",
            ".unity-button{box-sizing:border-box;background-color:transparent;border:0;padding:0;pointer-events:auto}",
            ".unity-button:hover{opacity:0.86}",
            ".unity-button:active{opacity:0.68}",
        ]
        if self.text.enabled:
            self.css.extend([".unity-localized,.unity-heading,.unity-choice{font-family:Noto Sans CJK SC;}",
                             ".unity-text{font-effect:shadow(1px 1px #140f3280);}"])

    def parts(self, owner):
        return [part for part in self.components.get(owner, ()) if str(part.data.get("m_Enabled", 1)) != "0"]

    def active(self, owner, parent_is_root=False):
        go = self.objects.get(owner)
        if go is None or (str(go.data.get("m_IsActive", 1)) == "0"
                          and owner not in self.options.get("initiallyHidden", ())):
            return False
        if parent_is_root and self.options.get("rootChildren") and owner not in self.options["rootChildren"]:
            return False
        if owner in self.options.get("exclude", ()):
            return False
        name = str(go.data.get("m_Name", "")).casefold()
        return not any(token and str(token).casefold() in name for token in self.excluded)

    def graphic(self, control, data, scale, size):
        sprite = data.get("m_Sprite", {})
        meta = _control_metadata("image", data)
        if control["kind"] == "button":
            control["graphic"] = meta
        attrs = (f' data-unity-image-type="{meta["imageType"]}"'
                 f' data-unity-alpha="{meta["alpha"]:.5f}"')
        if meta["imageType"] in ("sliced", "tiled") and min(size) >= .5:
            multiplier = _number(data.get("m_PixelsPerUnitMultiplier"), 1.)
            if multiplier <= 0:
                raise ValueError("Invalid UGUI pixels per unit multiplier")
            patch = (meta["imageType"], round(size[0]), round(size[1]),
                     str(data.get("m_FillCenter", 1)) != "0", self.layout.pixels_per_unit / multiplier)
            if "focusCenter" in control:
                patch += (control["focusCenter"],)
            sprite = dict(sprite, _uiPatch=patch)
        src = self.resolver(sprite) if self.resolver and local(sprite) != "0" else None
        if control["source"] in self.initial_images:
            src = self.initial_images[control["source"]]
        if self.music_icons:
            player = self.options["music"]
            for field, icon in (("play", "play"), ("shuffle", "shuffleOff"), ("loop", "repeatOff"),
                                ("previous", "skip"), ("next", "skip"), ("mute", "audible")):
                if control["source"] == player[field] and icon in self.music_icons:
                    src = self.music_icons[icon]
        if not src:
            return attrs, ""
        meta["texture"] = src
        if control["kind"] == "image":
            control["texture"] = src
        # RmlUi inherits opacity. An explicit value replaces its parent's value.
        # Keep opaque icons inheritable for hover and restore states.
        effective = meta["alpha"] * control["canvasGroupAlpha"]
        style = f"opacity:{effective:.5f};" if effective < .99999 else ""
        if min(scale) < 0:
            style += f"transform:scale({-1 if scale[0]<0 else 1},{-1 if scale[1]<0 else 1});"
        if meta["color"][:3] != [1., 1., 1.]:
            style += f"image-color:{_css_color(data.get('m_Color'), opaque=True)};"
        markup = (f'<img id="{control["id"]}-graphic" class="unity-graphic" style="{style}" '
                  f'src="{html.escape(src, quote=True)}" />')
        return attrs, markup

    def node(self, key, parent=None, inherited=(1., True, True, True), preview=None, owned_hit=False):
        tr = self.transforms[key].data
        owner = local(tr["m_GameObject"])
        root = parent is None
        if not self.active(owner):
            return ""
        name = self.objects[owner].data.get("m_Name", owner)
        control_id = ("summary-" if preview is not None else "unity-") + owner
        style, rect, area = self.layout.geometry(owner, tr, parent, root)
        parts = self.parts(owner)
        local_alpha, interact, rays = _canvas_group_state(parts)
        ignore = any(p.kind == "CanvasGroup" and str(p.data.get("m_IgnoreParentGroups")) == "1"
                     for p in parts)
        alpha = local_alpha * inherited[0]
        interact = interact and (ignore or inherited[1])
        rays = rays and (ignore or inherited[2])
        summary = self.options.get("summaries", {}).get(owner) if preview is None else None
        hidden = (owner in self.options.get("initiallyHidden", ()) or summary is not None) and preview is None
        visible = inherited[3] and not hidden and alpha > .00001
        states = (alpha, interact, rays, visible)
        if alpha < .99999:
            style += f"opacity:{alpha:.5f};"
        if not rays or alpha <= .00001:
            style += "pointer-events:none;"
        candidates = {_component_kind(part): part.data for part in parts}
        # A shared action owns its transparent child hit areas in both views.
        # Preserve nested controls with their own authored callbacks.
        if (owned_hit and "button" in candidates and owner not in self.shared_buttons
                and _color(candidates.get("image", {}).get("m_Color"))[3] <= .00001
                and not _event_count(candidates["button"].get("m_OnClick"))):
            candidates.pop("button")
        if preview is not None and owner not in preview.get("buttons", ()):
            candidates.pop("button", None)
        kind = next((k for k in ("button", "text", "image") if k in candidates), "container")
        data = candidates.get(kind, {})
        row = {"id": control_id, "source": owner, "name": name, "kind": kind,
               "initiallyVisible": visible, "canvasGroupAlpha": alpha,
               "canvasGroupInteractable": interact, "canvasGroupBlocksRaycasts": rays,
               **rect, **_control_metadata(kind, data, control_id)}
        if preview is not None:
            row["summaryOf"] = "unity-" + owner
            if kind == "button":
                row["action"] = "ui.click:unity-" + owner
        self.controls.append(row)
        attrs = ' style="display:none"' if hidden else ""
        classes = "unity-" + kind
        content = ""
        if kind == "text":
            row["fontSize"] = float(self.options.get("fontSizes", {}).get(owner, row["fontSize"]))
            font_size = max(0., row["fontSize"] * area[1][1])
            color = data.get("m_fontColor", data.get("m_color", data.get("m_Color")))
            style += (f"font-size:{self.layout.length(font_size)};text-align:{row['alignment']};"
                      f"color:{_css_color(color)};")
            if str(data.get("m_VerticalAlignment")) == "512" and area[0][1] > 0:
                style += f"line-height:{self.layout.length(area[0][1]*area[1][1])};"
            raw = self.options.get("initialText", {}).get(owner, _text_value(data))
            content = html.escape(self.text.bind(control_id, raw))
            clock = self.options.get("clock") or {}
            for field in ("date", "time"):
                if clock.get(field) == owner and preview is None:
                    attrs += f' data-initial-text="local-{field}"'
                    break
            if control_id in self.text.labels or any(ord(c) > 255 for c in content):
                classes += " unity-localized"
        elif "image" in candidates:
            graphic_attrs, content = self.graphic(row, candidates["image"], rect["scale"], area[0])
            attrs += graphic_attrs
            if not content and kind == "image" and not self.children.get(key) and alpha == 1:
                style += f"opacity:{row['alpha']:.5f};"
        self.css.append(f"#{control_id}{{{style}}}")
        group, included = [], []
        for child in self.children.get(key, ()):
            tr_child = self.transforms[child].data
            child_owner = local(tr_child["m_GameObject"])
            if self.active(child_owner, root):
                included.append(child)
                child_parts = self.parts(child_owner)
                if not any(str(p.data.get("m_IgnoreLayout")) == "1" for p in child_parts):
                    group.append((child_owner, tr_child, child_parts))
        self.layout.arrange(parts, group, area[0])
        own = kind == "button" and owner in self.shared_buttons
        content += "".join(self.node(child, area, states, preview, own) for child in included)
        collapsed = self.node(key, parent, inherited, summary) if summary is not None else ""
        if kind == "button":
            disabled = " disabled" if not row["interactable"] or not interact or alpha <= .00001 else ""
            return (f'<button id="{control_id}" class="unity-button"{attrs} '
                    f'data-unity-source="{owner}" data-action="{row["action"]}"{disabled}>'
                    f'{content}</button>{collapsed}')
        return (f'<div id="{control_id}" class="{classes}"{attrs} '
                f'aria-label="{html.escape(name, quote=True)}">{content}</div>{collapsed}')


def compile_canvases(docs, output: Path | None = None, sprite_resolver=None,
                     hidden_name_contains=(), presentation=None):
    """Compile every authored Canvas into deterministic RML, RCSS and controls."""
    objects = {key: obj for key, obj in docs.items() if obj.kind == "GameObject"}
    transforms, children, components = {}, {}, {}
    for key, obj in docs.items():
        if obj.kind in ("Transform", "RectTransform"):
            transforms[key] = obj
            children.setdefault(local(obj.data.get("m_Father", {})), []).append(key)
        if "m_GameObject" in obj.data:
            components.setdefault(local(obj.data["m_GameObject"]), []).append(obj)
    ordered_children(transforms, children)
    canvas_owners = {local(obj.data.get("m_GameObject", {})) for obj in docs.values() if obj.kind == "Canvas"}
    canvas_enabled = {local(obj.data.get("m_GameObject", {})): obj.data.get("m_Enabled", "1") != "0"
                      for obj in docs.values() if obj.kind == "Canvas"}
    roots = [key for key, tr in transforms.items() if local(tr.data.get("m_GameObject", {})) in canvas_owners]
    roots.sort()
    result = []
    for index, root in enumerate(roots):
        owner = local(transforms[root].data["m_GameObject"])
        options = {k: v for k, v in (presentation or {}).items() if k in ("locale", "strings")}
        if presentation and str(presentation.get("canvas", owner)) == owner:
            options = presentation
        layout = CanvasLayout(components.get(owner, ()), options)
        canvas = _Canvas(objects, transforms, components, children, layout, sprite_resolver, hidden_name_contains)
        canvas.documents = docs
        body = canvas.node(root) if canvas_enabled.get(owner, True) else ""
        controls, css = canvas.controls, canvas.css
        stem = f"unity-canvas-{index:03d}-{owner}"
        menus, adapters = compile_menus(canvas, output, stem) if body else ("", {})
        body = getattr(canvas, "underlay", "") + body + menus
        descriptor = {"id": owner, "name": objects.get(owner).data.get("m_Name", owner),
                      "rml": f"assets:/{stem}.rml", "rcss": f"assets:/{stem}.rcss",
                      "controls": f"assets:/{stem}.controls.json", "controlCount": len(controls), **adapters}
        if canvas.text.enabled:
            descriptor["localization"] = {"locale": canvas.text.locale, "keys": len(canvas.text.table),
                                          "bound": len(canvas.text.labels), "missing": sorted(canvas.text.missing)}
        if output is not None:
            output.mkdir(parents=True, exist_ok=True)
            # RmlUi resolves a linked RCSS relative to the document. Keeping
            # the link in the generated document makes the asset relocatable
            # and lets the native GameUi host load the complete Canvas output.
            escape = ' data-action-on-escape="ui.close"' if menus else ""
            (output / f"{stem}.rml").write_text(
                f"<rml><head><link type=\"text/rcss\" href=\"{stem}.rcss\" /></head>"
                f"<body id=\"{owner}\"{escape}>{body}</body></rml>\n", encoding="utf-8")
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

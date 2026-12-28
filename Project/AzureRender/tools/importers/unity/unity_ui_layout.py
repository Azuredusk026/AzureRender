"""CanvasScaler, RectTransform and fixed-size Unity layout group geometry."""
from __future__ import annotations

import math

from unity_source import local


def _value(data, key, default=0.0):
    number = float(data.get(key, default))
    if not math.isfinite(number):
        raise ValueError(f"Invalid UI layout value for {key}")
    return number


def _pair(data, name, default=(0, 0)):
    point = data.get(name, {})
    return [_value(point, axis, base) for axis, base in zip("xy", default)]


def _active(data, name, default=1):
    return str(data.get(name, default)) != "0"


def ordered_children(transforms, children):
    """Order by serialized sibling index, retaining injected prefab children."""
    for key, group in children.items():
        if key not in transforms:
            continue
        order = {local(ref): i for i, ref in enumerate(transforms[key].data.get("m_Children", ()))}
        group.sort(key=lambda child: order.get(child, len(order)))


def _axis(component):
    # The serialized UI DLL may expose only the MonoScript fileID.
    ids = {"-405508275": 0, "1297475563": 1}
    if component.kind in ("HorizontalLayoutGroup", "VerticalLayoutGroup"):
        return int(component.kind == "VerticalLayoutGroup")
    if "m_Spacing" in component.data and "m_ChildAlignment" in component.data:
        return ids.get(local(component.data.get("m_Script")))
    return None


class CanvasLayout:
    """Calculate a child's offsets in parent space, scaling each authored pixel once."""

    def __init__(self, components, presentation):
        self.config = presentation
        self.unit, self.factor = "px", 1.
        self.pixels_per_unit = 100.
        self.extent = [0., 0.]
        self.positions = {}
        for part in components:
            data = part.data
            if not _active(data, "m_Enabled") or str(data.get("m_UiScaleMode")) != "1":
                continue
            self.extent = _pair(data, "m_ReferenceResolution", (800, 600))
            self.pixels_per_unit = _value(data, "m_ReferencePixelsPerUnit", 100)
            if min(self.extent) <= 0:
                raise ValueError("CanvasScaler requires positive reference dimensions")
            # Width/height matching at the endpoints maps directly to RCSS.
            axis = int(_value(data, "m_MatchWidthOrHeight") >= .5)
            self.unit, self.factor = ("vw", "vh")[axis], 100 / self.extent[axis]
            break

    def length(self, value):
        if self.unit == "px":
            return f"{value:.3f}px"
        return f"{value * self.factor:.5f}{self.unit}"

    def rect(self, owner, data):
        rect = {"anchorMin": _pair(data, "m_AnchorMin"), "anchorMax": _pair(data, "m_AnchorMax"),
                "anchoredPosition": _pair(data, "m_AnchoredPosition"),
                "sizeDelta": _pair(data, "m_SizeDelta", (100, 40)),
                "pivot": _pair(data, "m_Pivot", (.5, .5)), "scale": _pair(data, "m_LocalScale", (1, 1))}
        for name, pair in self.config.get("rects", {}).get(owner, {}).items():
            if name not in rect or not isinstance(pair, list) or len(pair) != 2 or not all(
                    isinstance(n, (int, float)) and math.isfinite(n) for n in pair):
                raise ValueError(f"Invalid UI rectangle override for {owner}.{name}")
            rect[name] = pair
        if owner in self.positions:
            x, y, w, h = self.positions[owner]
            rect.update(anchorMin=[0, 1], anchorMax=[0, 1], sizeDelta=[w, h],
                        anchoredPosition=[x + w * rect["pivot"][0], -y - h * (1 - rect["pivot"][1])])
        return rect

    def geometry(self, owner, data, parent, root):
        rect = self.rect(owner, data)
        if root:
            return "position:absolute;left:0;top:0;width:100%;height:100%;", rect, (self.extent, [1., 1.])
        parent_size, inherited = parent
        scale = [abs(n) for n in rect["scale"]]
        total_scale = [p*s for p, s in zip(inherited, scale)]
        size = []
        style = ["position:absolute"]
        for i, (edge, far, dim) in enumerate((("left", "right", "width"), ("top", "bottom", "height"))):
            low, high, pivot = rect["anchorMin"][i], rect["anchorMax"][i], rect["pivot"][i]
            offset = rect["anchoredPosition"][i]
            if i:
                low, high, pivot, offset = 1-high, 1-low, 1-pivot, -offset
            delta = rect["sizeDelta"][i]
            size.append(max(0, (high-low)*parent_size[i]+delta))
            near_margin = (offset - delta * scale[i] * pivot) * inherited[i]
            far_margin = (-offset - delta * scale[i] * (1-pivot)) * inherited[i]
            start = low + (high-low) * pivot * (1-scale[i])
            end = high - (high-low) * (1-pivot) * (1-scale[i])
            style += [f"{edge}:{start*100:.5f}%", f"margin-{edge}:{self.length(near_margin)}"]
            if abs(high-low) < 1e-6:
                style.append(f"{dim}:{self.length(size[-1]*total_scale[i])}")
            else:
                style += [f"{far}:{(1-end)*100:.5f}%", f"margin-{far}:{self.length(far_margin)}"]
        return ";".join(style)+";", rect, (size, total_scale)

    def arrange(self, parts, children, size):
        """Lay out fixed and preferred-size children with authored alignment/spacing."""
        group = next((part for part in parts if _axis(part) is not None), None)
        if not children or group is None:
            return
        data, main = group.data, _axis(group)
        padding = data.get("m_Padding", {})
        alignment = int(data.get("m_ChildAlignment", 0))
        if _active(data, "m_ReverseArrangement", 0):
            children.reverse()
        cells = [[0., 0., *self.rect(oid, tr)["sizeDelta"]] for oid, tr, _ in children]
        for i, dimension in enumerate(("Width", "Height")):
            start = _value(padding, ("m_Left", "m_Top")[i])
            end = _value(padding, ("m_Right", "m_Bottom")[i])
            spacing = _value(data, "m_Spacing") if main == i else 0.
            available = size[i] - start - end
            align = (alignment % 3 if i == 0 else alignment // 3) / 2
            expand = _active(data, "m_ChildForceExpand"+dimension, 0)
            control = _active(data, "m_ChildControl"+dimension, 0)
            for cell, (_, _, components) in zip(cells, children):
                if control:
                    pref = max((_value(c.data, "m_Preferred"+dimension, -1) for c in components), default=-1)
                    if pref >= 0:
                        cell[i+2] = pref
            length = sum(cell[i+2] for cell in cells) + spacing*(len(cells)-1)
            extra = max(available-length, 0) if i == main else 0
            cursor = start + (0 if expand else extra*align)
            for cell in cells:
                gap = (extra/len(cells) if expand else 0) if i == main else max(available-cell[i+2], 0)
                if control and expand:
                    cell[i+2] += gap
                    gap = 0
                cell[i] = cursor + gap * align
                if i == main:
                    cursor += cell[i+2] + gap + spacing
        for cell, (oid, _, _) in zip(cells, children):
            self.positions[oid] = cell

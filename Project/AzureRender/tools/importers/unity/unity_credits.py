"""Build the end roll from an ordered array of CanvasGroups and their UGUI children."""
from __future__ import annotations

from html import escape
from math import isfinite

from unity_source import local


def credit_sequence(docs, data):
    groups = []
    for ref in data["_creditsCanvasGroups"]:
        part = docs.get(local(ref))
        if not part or part.kind != "CanvasGroup":
            raise ValueError("Invalid credit group")
        groups.append(local(part.data["m_GameObject"]))
    if not 0 < len(groups) <= 256 or len(set(groups)) != len(groups):
        raise ValueError("Invalid credit sequence")
    ramp, hold, end, delay = (float(data[k]) for k in ("FadeInSeconds", "ShowSeconds", "FadeOutSeconds",
                                                        "DelayNextCreditSeconds"))
    period = ramp + hold + end + delay
    if not 0 < period <= 600 or min(ramp, hold, end, delay) < 0 or hold <= 0:
        raise ValueError("Invalid credit time")
    return dict(pages=len(groups), period=period, ramp=ramp, hold=hold, fade=end), groups


def _rows(canvas, root):
    """Adjacent opposing labels under one parent form one serialized two-column line."""
    seen = set()

    def entries(key):
        if key in seen:
            raise ValueError("Cyclic credit layout")
        seen.add(key)
        tr = canvas.transforms[key].data
        owner = local(tr["m_GameObject"])
        if key != root and str(canvas.objects[owner].data.get("m_IsActive")) == "0":
            return
        for part in canvas.parts(owner):
            if "m_Sprite" in part.data or "m_text" in part.data or "m_Text" in part.data:
                yield local(tr["m_Father"]), owner, tr, part.data
        for child in canvas.children.get(key, ()):
            yield from entries(child)

    result = []
    for parent, owner, rect, data in entries(root):
        align = str(data.get("m_HorizontalAlignment", "2"))
        size = [float(rect["m_SizeDelta"][axis]) for axis in "xy"]
        font = float(data.get("m_fontSize", 0))
        if not all(isfinite(x) and 0 <= x <= 8192 for x in (*size, font)):
            raise ValueError("Invalid end roll size")
        key = (parent, align)
        entry = (owner, data, size, font)
        if align == "1" and result and result[-1][0] == (parent, "4") and len(result[-1][1]) == 1:
            result[-1][1].append(entry)
        else:
            result.append((key, [entry]))
    if not result:
        raise ValueError("Empty credit page")
    return [line for _, line in result]


def credits(canvas, owner_keys, fields, writer, graphic):
    spec, groups = credit_sequence(canvas.documents, fields)
    length = canvas.layout.length
    spec["id"] = writer.element("credits")
    markup = []
    for i, owner in enumerate(groups, 1):
        root = owner_keys[owner]
        lines = _rows(canvas, root)
        scale = abs(float(canvas.transforms[root].data.get("m_LocalScale", {}).get("y", 1)))
        gaps = [float(part.data["m_Spacing"]) for part in canvas.parts(owner) if "m_Spacing" in part.data]
        gap = gaps[0] if gaps else 0
        heights = [max(max(size[1], font * 1.3) for _, _, size, font in row) for row in lines]
        height = sum(heights) + gap * (len(lines)-1)
        if not (0 < height and 0 < scale <= 8 and 0 <= gap <= 100):
            raise ValueError("Invalid end roll scale")
        scale = min(scale, canvas.layout.extent[1] * .9 / height)
        y = (canvas.layout.extent[1] - height * scale) / 2
        markup.append(f'<div id="{spec["id"]}-{i}" class="stage-layer" style="display:none">')
        for row, line_height in zip(lines, heights):
            h = length(line_height*scale)
            for n, (key, data, size, font) in enumerate(row):
                style = f"position:absolute;top:{length(y)};height:{h};"
                if "m_Sprite" in data:
                    width = size[0] * scale
                    style += f"width:{length(width)};left:{length((canvas.layout.extent[0]-width)/2)};"
                    content = graphic(writer.element("mark-" + key), data, size)
                else:
                    text = str(data.get("m_text", data.get("m_Text", ""))).strip()
                    content = escape(text)
                    side = "right" if n == 0 else "left"
                    style += f"font-size:{length(font*scale)};line-height:{h};white-space:nowrap;"
                    if len(row) == 1:
                        style += "width:100%;left:0;text-align:center;"
                    else:
                        style += f"width:48%;{side}:50.7%;text-align:{side};"
                markup.append(f'<div class="stage-item" style="{style}">{content}</div>')
            y += (line_height + gap) * scale
        markup.append("</div>")
    return spec, "".join(markup)

"""Resolve packed Sprite rectangles and UGUI patch images in reference pixels."""

from PIL import Image, ImageOps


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


def _patch_edges(size, length, near, far, scale):
    near, far = round(near), round(far)
    if min(near, far) < 0 or near + far > size:
        raise ValueError("Invalid Sprite border")
    factor = min(scale, length / max(near + far, 1))
    first = round(near * factor)
    return (0, near, size - far, size), (0, first, max(first, length - round(far * factor)), length)


def _tile(part, width, height):
    # UGUI starts at the bottom left and clips the final partial tile.
    result = Image.new("RGBA", (width, height))
    result.paste(part, (0, height - part.height))
    x, y = part.size
    while x < width:
        result.paste(result.crop((0, 0, min(x, width-x), height)), (x, 0))
        x *= 2
    while y < height:
        top = max(height - 2*y, 0)
        result.paste(result.crop((0, y+top, width, height)), (0, top))
        y *= 2
    return result


def render_patches(image, sprite, patch):
    """Rebuild a nine-sliced or tiled image without stretching its corners."""
    mode, width, height, fill, units, *center = patch
    if not (0 < width <= 8192 and 0 < height <= 8192 and width * height <= 16777216):
        raise ValueError("Invalid UGUI patch size")
    pixels = float(sprite.get("m_PixelsToUnits", 100))
    if not (0 < pixels and 0 < units and 0 < units / pixels <= 128):
        raise ValueError("Invalid Sprite pixels per unit")
    scale = units / pixels
    left, bottom, right, top = (float(sprite.get("m_Border", {}).get(key, 0)) for key in "xyzw")
    xs, x = _patch_edges(image.width, width, left, right, scale)
    ys, y = _patch_edges(image.height, height, top, bottom, scale)
    result = Image.new("RGBA", (width, height))
    for j in range(3):
        for i in range(3):
            if i == j == 1 and not fill:
                continue
            w, h = x[i+1] - x[i], y[j+1] - y[j]
            if not w or not h:
                continue
            tiled = mode == "tiled"
            x0, x1, y0, y1 = xs[i], xs[i+1], ys[j], ys[j+1]
            # A zero-width center in a sliced Unity Sprite still spans the
            # destination. Both UVs sample the same bilinear seam texel.
            thin_x, thin_y = x0 == x1, y0 == y1
            if tiled and (thin_x or thin_y):
                continue
            if thin_x:
                x0, x1 = max(0, x0 - 1), min(image.width, x1 + 1)
            if thin_y:
                y0, y1 = max(0, y0 - 1), min(image.height, y1 + 1)
            part = image.crop((x0, y0, x1, y1))
            if thin_x or thin_y:
                part = part.resize((1 if thin_x else part.width, 1 if thin_y else part.height),
                                   Image.Resampling.BILINEAR)
            tw = max(1, round(part.width * scale)) if tiled and i == 1 else w
            th = max(1, round(part.height * scale)) if tiled and j == 1 else h
            if tw * th > 16777216:
                raise ValueError("Oversize UGUI tile")
            if part.size != (tw, th):
                part = part.resize((tw, th), Image.Resampling.BILINEAR)
            if part.size != (w, h):
                part = _tile(part, w, h)
            result.paste(part, (x[i], y[j]))
    if center:
        return _align_mask(result, *center)
    return result


def _align_mask(image, center):
    """Move the source aperture to a reflowed target, preserving the feathered edge."""
    x, y = center
    corners = {image.getpixel((i, j)) for i in (0, image.width-1) for j in (0, image.height-1)}
    box = ImageOps.invert(image.getchannel("A")).getbbox()
    if (not box or len(corners) != 1 or image.getpixel((0, 0))[3] != 255
            or not (0 <= x < image.width and 0 <= y < image.height)):
        raise ValueError("Invalid focus mask aperture")
    left, top, right, bottom = box
    aligned = Image.new("RGBA", image.size, corners.pop())
    aligned.paste(image, (round(x - (left+right)/2), round(y - (top+bottom)/2)))
    return aligned

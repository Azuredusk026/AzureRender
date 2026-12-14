"""Bake non-overlapping angular transitions for the existing linear diffuse ramp."""

from io import BytesIO
from math import ceil

from PIL import Image

from tools.npr_room.room_night_style import soft_band


def angular_steps(colors, transitions):
    """Return a 256-sample linear RGBA response with one smoothstep per edge."""
    if len(colors) != len(transitions)+1 or not 1 <= len(transitions) <= 255:
        raise ValueError("Expected one more color than transitions")
    row = Image.new("RGBA", (256, 1))
    previous = 0.
    for index, (center, width) in enumerate(transitions):
        if any(type(v) not in (int, float) for v in (center, width)):
            raise ValueError("Expected numeric transition parameters")
        start = center-width/2
        if start < previous:
            raise ValueError("Overlapping angular transitions")
        data = soft_band(center, width, colors[index], colors[index+1])
        # Keep every sample of the previous edge, even for sub-texel gaps.
        column = ceil(previous*255)
        with Image.open(BytesIO(data)) as layer:
            row.paste(layer.crop((column, 0, 256, 1)), (column, 0))
        previous = center+width/2
    output = BytesIO()
    row.save(output, format="PNG")
    return output.getvalue()

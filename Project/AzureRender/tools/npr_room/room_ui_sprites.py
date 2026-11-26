"""Extract verified PC room interface sprites with their original transparent bounds."""
import json

from PIL import Image

from tools.npr_room.reference_inventory import digest


def stage_images(assets, inventory, slots):
    catalog = inventory.parent.parent / "image-catalog"
    images = json.loads((catalog / "image-catalog.json").read_bytes())["slots"]
    sprites = json.loads((inventory.parent / "sprite-catalog.json").read_bytes())["slots"]
    outputs = {}
    for guid, filename in slots:
        sprite = sprites[guid]
        source = images[sprite["texture"]]
        atlas = catalog / source["media"]
        if sprite["state"] != "region-mapped" or digest(atlas) != source["sha256"]:
            raise ValueError(f"Invalid room interface sprite: {guid}")
        rect = sprite["textureRectangle"]
        with Image.open(atlas) as image:
            left, bottom = round(rect["x"]), image.height - round(rect["y"])
            region = image.crop((left, bottom - round(rect["height"]), left + round(rect["width"]), bottom))
            logical = sprite["logicalRectangle"]
            canvas = Image.new("RGBA", (round(logical["width"]), round(logical["height"])))
            offset = sprite["textureOffset"]
            canvas.paste(region, (round(offset["x"]), canvas.height - region.height - round(offset["y"])))
            with (assets / filename).open("xb") as target:
                canvas.save(target, format="PNG")
        outputs[filename] = {"sprite": guid, "atlasSHA256": source["sha256"], "sha256": digest(assets / filename)}
    return outputs


def tile_panel(assets, inventory, images, source, output, width, height, crop_top=0):
    catalog = json.loads((inventory.parent / "sprite-catalog.json").read_bytes())["slots"]
    border = catalog[images[source]["sprite"]]["border"]
    if round(border["x"]) or round(border["z"]):
        raise ValueError("Expected a horizontally repeated panel with no side borders")
    top, bottom = round(border["w"]), round(border["y"])
    with Image.open(assets / source) as tile:
        centre = tile.crop((0, top, tile.width, tile.height - bottom))
        if centre.height < 1 or top + bottom > height or not 0 <= crop_top < height:
            raise ValueError("Invalid vertical panel borders")
        column = Image.new("RGBA", (tile.width, height))
        column.paste(tile.crop((0, 0, tile.width, top)), (0, 0))
        if bottom:
            column.paste(tile.crop((0, tile.height-bottom, tile.width, tile.height)), (0, height-bottom))
        # Unity places whole centre tiles from the bottom and clips the topmost one.
        end = height - bottom
        while end > top:
            size = min(centre.height, end - top)
            column.paste(centre.crop((0, centre.height-size, tile.width, centre.height)), (0, end-size))
            end -= size
    panel = Image.new("RGBA", (width, height - crop_top))
    column = column.crop((0, crop_top, column.width, height))
    for left in range(0, width, column.width):
        panel.paste(column, (left, 0))
    with (assets / output).open("xb") as target:
        panel.save(target, format="PNG")
    images[output] = {"source": source, "sha256": digest(assets / output)}

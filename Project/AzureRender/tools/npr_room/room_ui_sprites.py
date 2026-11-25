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

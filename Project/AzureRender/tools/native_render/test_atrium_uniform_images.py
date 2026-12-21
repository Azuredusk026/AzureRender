"""Validate conservative reduction of constant embedded glTF images."""
from copy import deepcopy
import hashlib
from io import BytesIO
from pathlib import Path
import tempfile
import unittest

from PIL import Image
from PIL.PngImagePlugin import PngInfo

from . import atrium_uniform_images as images


def texture(pixel=(0, 0, 0, 255), size=256, mode="RGBA", delta=None, metadata=False):
    image = Image.new(mode, (size, size), pixel)
    if delta is not None:
        image.putpixel((size-1, size-1), delta)
    buffer = BytesIO()
    info = PngInfo()
    if metadata:
        info.add(b"gAMA", (45455).to_bytes(4, "big"))
        info.add(b"sRGB", b"\x00")
    image.save(buffer, "PNG", pnginfo=info)
    return buffer.getvalue()


def mesh(blobs):
    binary = b"GEOM"
    doc = {"asset": {"version": "2.0"}, "materials": [{}], "textures": [],
           "samplers": [{"magFilter": 9729}], "images": [], "bufferViews": []}
    for i, (role, blob) in enumerate(blobs.items()):
        binary += b"\0" * (-len(binary) % 4)
        doc["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(blob)})
        binary += blob
        doc["images"].append({"mimeType": "image/png", "bufferView": i})
        doc["textures"].append({"sampler": 0, "source": i})
        parent = doc["materials"][0]
        if role in ("metallicRoughness", "baseColor"):
            parent = parent.setdefault("pbrMetallicRoughness", {})
        parent[role+"Texture"] = {"index": i}
    return doc, binary


class UniformImageTests(unittest.TestCase):
    def test_roundtrip(self):
        normal = (128, 128, 255, 255)
        orm = (21, 11, 212, 30)
        doc, raw = mesh(dict(normal=texture(normal), emissive=texture(metadata=True),
                             metallicRoughness=texture(orm), baseColor=texture()))
        before = deepcopy(doc)
        with tempfile.TemporaryDirectory() as root:
            file = Path(root)/"input.glb"
            file.write_bytes(images.pack(deepcopy(doc), raw))
            start = file.read_bytes()
            updated, changes = images.derive(file)
            self.assertEqual(start, file.read_bytes())
            self.assertEqual((updated, changes), images.compact(doc, raw))
            self.assertEqual(before, doc)
            self.assertEqual([i["role"] for i in changes], list(images.ROLES))
            file.write_bytes(updated)
            output, chunks = images.read_glb(file)
            self.assertIsNone(images.derive(file))
        for key in ("samplers", "materials", "textures"):
            self.assertEqual(doc[key], output[key])
        self.assertEqual(output["images"][-1], doc["images"][-1])
        self.assertEqual(chunks[1][1][:len(raw)], raw)
        for change, pixel in zip(changes, [(0, 0, 0, 255), normal, orm]):
            view = output["bufferViews"][output["images"][change["image"]]["bufferView"]]
            start = view["byteOffset"]
            self.assertEqual(start % 4, 0)
            encoded = chunks[1][1][start:start+view["byteLength"]]
            self.assertEqual(change["after"], hashlib.sha256(encoded).hexdigest())
            with Image.open(BytesIO(encoded)) as image:
                self.assertEqual(image.size, (2, 2))
                self.assertEqual(image.tobytes(), bytes(pixel)*4)
                if change["role"] == "emissive":
                    self.assertEqual((image.info["gamma"], image.info["srgb"]), (.45455, 0))
            self.assertEqual(change["decodedBytesSaved"], (256*256-4)*4)

    def test_skip_varying_and_unsupported_data(self):
        for raw in (texture((0, 0, 0, 254)), texture(delta=(1, 0, 0, 255)),
                    texture(delta=(0, 0, 0, 254)), texture(size=255), texture(0, mode="I;16"),
                    texture(0, mode="P"), b"not an image"):
            self.assertIsNone(images.compact(*mesh(dict(emissive=raw))))
        self.assertIsNone(images.compact(*mesh(dict(normal=texture((127, 128, 255, 255))))))
        self.assertIsNone(images.compact(*mesh(dict(baseColor=texture()))))

    def test_shared_and_extended(self):
        doc, raw = mesh(dict(emissive=texture()))
        for extra in ({"alphaMode": "BLEND"}, {"extras": {"runtime": 2}},
                      {"occlusionTexture": {"index": 0}}, {"extensions": {"custom": {}}}):
            other = deepcopy(doc)
            other["materials"][0].update(extra)
            self.assertIsNone(images.compact(other, raw))
        for field in ("textures", "materials"):
            other = deepcopy(doc)
            other[field].append(deepcopy(other[field][0]))
            self.assertIsNone(images.compact(other, raw))
        doc["extensionsUsed"] = ["KHR_texture_transform"]
        self.assertIsNone(images.compact(doc, raw))

    def test_role_selection(self):
        doc, raw = mesh(dict(emissive=texture(), normal=texture((128, 128, 255, 255))))
        self.assertIsNone(images.compact(doc, raw, roles=()))
        self.assertEqual([i["role"] for i in images.compact(doc, raw, ("normal",))[1]], ["normal"])
        for roles in (("baseColor",), "normal"):
            with self.assertRaises(ValueError):
                images.compact(doc, raw, roles=roles)

    def test_invalid_references(self):
        for bad in (-1, True, 1):
            for target, key in (("images", "bufferView"), ("textures", "source"),
                                ("bufferViews", "byteOffset")):
                doc, raw = mesh(dict(emissive=texture()))
                doc[target][0][key] = 2**30 if bad == 1 and type(bad) is int else bad
                with self.assertRaises(ValueError):
                    images.compact(doc, raw)

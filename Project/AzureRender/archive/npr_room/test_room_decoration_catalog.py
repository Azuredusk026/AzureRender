"""Synthetic tests for the Room skin and renderer mappings."""

from pathlib import Path
from types import SimpleNamespace
from unittest import TestCase
from unittest.mock import mock_open, patch

from . import room_decoration_catalog as catalog


def table(*pairs):
    return {"m_list": [{"Key": key, "Value": value} for key, value in pairs]}


def link(n):
    return {"fileID": n}


def resource(n, guid):
    return dict(fileID=n, guid=guid)


class DecorationCatalogTests(TestCase):
    def setUp(self):
        self.scene = SimpleNamespace(documents={n: (t,) for n, t in enumerate([1, 1, 1, 23, 33, 114, 137, 33])},
                                     read=lambda k: {"m_GameObject": link(1 if k in (3, 4) else 2)})
        self.surface = dict(Material=resource(2100000, "mat"), MainTex=resource(2800000, "tex"))

    def test_enums_are_bijective(self):
        self.assertEqual(catalog.constants("enum DecorationSkinType { A = 0, B = 12 }", "Skin"), {0: "A", 12: "B"})
        for data in ("A = 0, B = 0", "A = 1, A = 2", ""):
            with self.assertRaisesRegex(ValueError, "decoration IDs"):
                catalog.constants("enum DecorationSkinType {" + data + "}", "Skin")
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            catalog.keyed_value({"values": table((3, 5), (3, 9))}, "values", 3)

    def test_model_and_skin_activation_are_additive_but_do_not_overlap(self):
        data = dict(_modelObjs=table((12, [link(1)])), _skinObjs=table((4, [link(2)])))
        self.assertEqual(catalog.bind(data, self.scene, "Active", 12, 4), ({"objects": [1, 2]}, {}))
        self.assertIsNone(catalog.bind(data, self.scene, "Active", 9, 6))
        data["_skinObjs"] = table((4, [link(1)]))
        with self.assertRaisesRegex(ValueError, "Duplicate active"):
            catalog.bind(data, self.scene, "Active", 12, 4)

    def test_common_binding_checks_object_ownership_and_complete_input_slots(self):
        appearance = dict(self.surface, Mesh=resource(4300000, "mesh"), EmissionTex=link(0))
        data = dict(_meshFilters=[link(4)], _meshRenderers=[link(3)], _skinDatas=table((11, appearance)))
        self.assertEqual(catalog.bind(data, self.scene, "Common", 2, 11),
                         ({"meshFilters": [4], "renderers": [3]}, appearance))
        for invalid in (dict(_meshFilters=[link(7)]), dict(_meshFilters=[link(3)]),
                        dict(_skinDatas=table((11, self.surface))), dict(_meshRenderers=[])):
            with self.assertRaises(ValueError):
                catalog.bind({**data, **invalid}, self.scene, "Common", 2, 11)
        self.assertIsNone(catalog.resolve_input(None, {}, {}, "EmissionTex", link(0)))
        with self.assertRaises(ValueError):
            catalog.resolve_input(None, {}, {}, "MainTex", link(0))

    def test_distinct_headphone_and_glasses_modes(self):
        head = dict(_modelDatas=table((1, dict(ModelObj=link(1), Renderer=link(6)))),
                    _skinDatas=table((9, self.surface)))
        self.assertEqual(catalog.bind(head, self.scene, "Headphone", 1, 9)[0], dict(objects=[1], renderers=[6]))
        with self.assertRaisesRegex(ValueError, "headphone model"):
            catalog.bind(head, self.scene, "Headphone", 2, 9)
        frames = dict(self.surface, Mesh=resource(4300000, "frame"), LensMesh=resource(4300000, "lens"))
        glasses = dict(_modelRootObj=link(1), _sunglasses=link(5), _frameMeshFilter=link(4),
                       _lensMeshFilter=link(7), _frameMeshRenderer=link(3), _skinDatas=table((3, frames)))
        for model, mode in ((3004, "sunglasses"), (3999, "hidden"), (3001, "glasses")):
            bound, inputs = catalog.bind(glasses, self.scene, "Glasses", model, 3)
            self.assertEqual(bound["mode"], mode)
            self.assertEqual(inputs, frames if model == 3001 else {})

    def test_texture_and_resources_require_exact_types_and_local_metadata(self):
        data = dict(_material=self.surface["Material"], _skinTextures=table((7, self.surface["MainTex"])))
        self.assertEqual(catalog.bind(data, self.scene, "MatTexture", 1, 7)[1], self.surface)
        with self.assertRaisesRegex(ValueError, "asset type"):
            catalog.resolve_input(None, {"tex": "wrong.mat"}, {}, "MainTex", self.surface["MainTex"])
        with patch.object(catalog, "local_input") as local:
            local.return_value.read_text.return_value = "guid: " + "a" * 32
            with self.assertRaisesRegex(ValueError, "metadata"):
                catalog.resolve_input(Path("assets"), {"tex": "t.png"}, {}, "MainTex", self.surface["MainTex"])

    def test_no_thumbnail_and_invalid_swatch(self):
        row = {k: dict(r=1, g=.5, b=0, a=1) for k in ("IconColor1", "IconColor2")}
        self.assertEqual(catalog.icon(None, {}, {}, dict(row, Thumbnail=link(0))), {"colors": ["ff8000ff"] * 2})
        row["IconColor1"]["a"] = -1
        with self.assertRaises(ValueError):
            catalog.icon(None, {}, {}, row)

    def test_transparency_may_shrink_content_but_not_the_source_canvas(self):
        sprite = dict(m_Rect=dict(x=0, y=0, width=32, height=24), m_SpriteAtlas=link(0),
                      m_RD=dict(texture=resource(2800000, "tex"),
                                textureRect=dict(x=1, y=2, width=27, height=22)))
        data = {k: dict(r=.5, g=0, b=.5, a=1) for k in ("IconColor1", "IconColor2")}
        data["Thumbnail"] = resource(21300000, "sprite")
        paths = {"sprite": "thumbnail.asset", "tex": "image.png"}
        sources = {key: dict(path=value) for key, value in paths.items()}
        png = b"\x89PNG\r\n\x1a\n" + b"\0\0\0\rIHDR" + (32).to_bytes(4, "big") + (24).to_bytes(4, "big")
        with patch.object(catalog, "UnityScene") as scene, patch.object(Path, "open", mock_open(read_data=png)):
            scene.return_value.read.return_value = sprite
            actual = catalog.icon(Path("assets"), paths, sources, data)
            self.assertEqual(actual["bounds"], [1, 2, 27, 22])
            self.assertEqual(actual["size"], [32, 24])
            sprite["m_RD"]["textureRect"]["height"] = 23
            with self.assertRaisesRegex(ValueError, "atlas"):
                catalog.icon(Path("assets"), paths, sources, data)
            sprite["m_Rect"]["height"] = 25
            with self.assertRaisesRegex(ValueError, "dimensions"):
                catalog.icon(Path("assets"), paths, sources, data)
            sprite["m_SpriteAtlas"] = link(9)
            with self.assertRaisesRegex(ValueError, "atlas"):
                catalog.icon(Path("assets"), paths, sources, data)

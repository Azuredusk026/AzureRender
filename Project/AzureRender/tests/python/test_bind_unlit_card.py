import engine_paths  # Shared tool imports for direct runs and discovery.
import base64
from pathlib import Path
import tempfile
import unittest

from PIL import Image

from cli.assets.bind_unlit_card import convert
from convert_material_semantics import read_asset, write_asset


class UnlitCardTests(unittest.TestCase):
    def test_preserve_other_slots_and_binary(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            model = root / 'base.glb'
            output = root / 'candidate.glb'
            texture = root / 'mask.png'
            Image.new('RGBA',(2,2),(18,27,35,64)).save(texture)
            other={'name':'other','pbrMetallicRoughness':{'metallicFactor':0.25}}
            document={'asset':{'version':'2.0'}, 'materials':[other,{'name':'card','extras':{'label':'x'}}],
                      'images':[{'uri':'existing.png'}], 'textures':[{'source':0}], 'samplers':[{}]}
            tail=b'\x04\x00\x00\x00BIN\x00abcd'
            write_asset(model,document,tail)
            source=model.read_bytes()
            convert(model,texture,output,'name:card',[.5,.6,.7,.8],True)
            result,binary=read_asset(output)
            self.assertEqual(binary,tail)
            self.assertEqual(result['materials'][0],other)
            card=result['materials'][1]
            self.assertTrue(card['doubleSided'])
            self.assertEqual(card['alphaMode'],'BLEND')
            self.assertEqual(card['pbrMetallicRoughness']['baseColorTexture']['index'],1)
            self.assertEqual(card['pbrMetallicRoughness']['baseColorFactor'],[.5,.6,.7,.8])
            self.assertEqual(card['extras']['label'],'x')
            self.assertEqual(result['textures'][1],{'source':1,'sampler':1})
            self.assertEqual(result['samplers'][1]['minFilter'],9985)
            self.assertEqual(base64.b64decode(result['images'][1]['uri'].split(',', 1)[1]),
                             texture.read_bytes())
            self.assertEqual(card['extras']['azureRenderMaterial']['surface']['lighting'], 'unlit')
            for target,slot in [(output,'name:card'),(model,'name:card'),(root/'absent.glb','unknown')]:
                with self.assertRaises(ValueError):
                    convert(model,texture,target,slot,[1,1,1,1],False)
            self.assertEqual(source,model.read_bytes())
            self.assertFalse((root/'absent.glb').exists())
            relocated = root / 'moved'
            relocated.mkdir()
            with self.assertRaises(ValueError):
                convert(model, texture, relocated / 'card.glb', 'name:card', [1,1,1,1], True)
            self.assertEqual(list(relocated.iterdir()), [])


if __name__=='__main__':
    unittest.main()

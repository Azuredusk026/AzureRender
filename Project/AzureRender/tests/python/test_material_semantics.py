import engine_paths
import copy
import importlib.util
from pathlib import Path
import unittest
import tempfile
import subprocess
import sys


class MaterialSemanticsTests(unittest.TestCase):
    def test_albedo_modulates_constant_emission_in_linear_rgb(self):
        texture = {'index': 2, 'texCoord': 1, 'extensions': {'KHR_texture_transform': {'offset': [.3, .2]}}}
        material = {'name': 'sugar', 'alphaMode': 'OPAQUE', 'emissiveFactor': [.5, .25, 1],
                    'extensions': {'KHR_materials_emissive_strength': {'emissiveStrength': 2}},
                    'pbrMetallicRoughness': {'baseColorFactor': [.8, .4, .3, .75], 'baseColorTexture': texture}}
        before = copy.deepcopy(material)
        result = self.tool.modulate_constant_emission(material)
        self.assertEqual(material, before)
        self.assertEqual(result, dict(before, emissiveFactor=[.4, .1, .3], emissiveTexture=texture))
        self.assertIsNot(result['emissiveTexture'], result['pbrMetallicRoughness']['baseColorTexture'])

    def test_emission_modulation_retains_defaults_and_rejects_existing_texture(self):
        self.assertEqual(self.tool.modulate_constant_emission({'emissiveFactor': [.1, .3, 0]}),
                         {'emissiveFactor': [.1, .3, 0]})
        for material in ({'emissiveTexture': {'index': 1}}, {'emissiveFactor': [1, True, 0]},
                         {'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, float('nan')]}}):
            with self.subTest(material=material), self.assertRaises(ValueError):
                self.tool.modulate_constant_emission(material)

    def test_hdr_emission_profile_preserves_base_and_alpha(self):
        albedo = '00000000-0000-4000-8000-000000000001'
        mask = '00000000-0000-4000-8000-000000000002'
        model = {'textures': [{'source': 0}], 'images': [{}]}
        material = {'alphaMode': 'BLEND', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}}}
        original = copy.deepcopy(material)
        profile = self.tool.emission_profile(material, model, {'0': albedo}, mask, [2, 1, .25])
        output = profile['surface']['materials'][0]
        self.assertEqual(output['alphaMode'], 'BLEND')
        self.assertEqual(output['emissiveFactor'], [1, .5, .125])
        self.assertEqual(output['extensions']['KHR_materials_emissive_strength']['emissiveStrength'], 2)
        self.assertEqual(profile['textures']['0']['asset'], albedo)
        self.assertEqual(profile['textures']['1'], {'usage': 'emissive', 'asset': mask})
        self.assertEqual(material, original)
        for bad in ([float('nan'), 1, 1], [-1, 0, 1], [1, 2]):
            with self.assertRaises(ValueError):
                self.tool.emission_profile(material, model, {'0': albedo}, mask, bad)

    def test_emission_profile_rebinds_the_sampler_and_preserves_other_extensions(self):
        asset = '00000000-0000-4000-8000-000000000001'
        material = {'emissiveTexture': {'index': 1}, 'extensions': {
            'KHR_materials_emissive_strength': {'emissiveStrength': 4},
            'KHR_materials_unlit': {}}}
        model = {'textures': [{'source': 0}, {'source': 1, 'sampler': 0}],
                 'samplers': [{'wrapS': 33071}]}
        document = self.tool.emission_profile(material, model, {}, asset, [0, .25, .5])
        surface = document['surface']
        self.assertEqual(surface['textures'], [{'source': 0, 'sampler': 0}])
        self.assertEqual(surface['samplers'], model['samplers'])
        self.assertEqual(surface['materials'][0]['extensions'], {'KHR_materials_unlit': {}})
        self.assertEqual(surface['materials'][0]['emissiveFactor'], [0, .25, .5])
        material['emissiveTexture']['index'] = -1
        with self.assertRaises(ValueError):
            self.tool.emission_profile(material, model, {}, asset, [0, 0, 0])

    def test_bind_missing_base_color_and_emission_in_one_slot(self):
        color = '00000000-0000-4000-8000-000000000003'
        mask = '00000000-0000-4000-8000-000000000004'
        material = {'alphaMode': 'MASK', 'alphaCutoff': .3, 'pbrMetallicRoughness': {
            'roughnessFactor': .6, 'baseColorTexture': {'index': 0, 'texCoord': 1}}}
        original = copy.deepcopy(material)
        model = {'textures': [{'source': 2, 'sampler': 0}], 'samplers': [{'wrapS': 33071}]}
        doc = self.tool.emission_profile(material, model, {}, mask, [2, 1, .5],
            base_color_asset=color, base_color_factor=[.8, .6, .4, .7])
        output = doc['surface']['materials'][0]
        pbr = output['pbrMetallicRoughness']
        self.assertEqual((output['alphaMode'], output['alphaCutoff']), ('MASK', .3))
        self.assertEqual((pbr['roughnessFactor'], pbr['baseColorFactor']), (.6, [.8, .6, .4, .7]))
        self.assertEqual(pbr['baseColorTexture']['texCoord'], 1)
        for binding, usage, expected in [(pbr['baseColorTexture'], 'albedo', color),
                                        (output['emissiveTexture'], 'emissive', mask)]:
            texture = doc['surface']['textures'][binding['index']]
            self.assertEqual(doc['textures'][str(texture['source'])], {'usage': usage, 'asset': expected})
        self.assertEqual(doc['surface']['textures'][pbr['baseColorTexture']['index']]['sampler'], 0)
        self.assertEqual(material, original)
        for bad in ([2, 0, 0, 1], [0, 0, 1], [0, 0, 1, float('nan')]):
            with self.assertRaises(ValueError):
                self.tool.emission_profile({}, {}, {}, mask, [1, 1, 1], base_color_factor=bad)

    def test_image_and_tint_can_be_replaced_independently(self):
        asset = '00000000-0000-4000-8000-000000000005'
        material = {'pbrMetallicRoughness': {'baseColorFactor': [.4, .3, .2, .1]}}
        doc = self.tool.emission_profile(material, {}, {}, asset, [1, 1, 1], base_color_asset=asset)
        result = doc['surface']['materials'][0]['pbrMetallicRoughness']
        self.assertEqual(result['baseColorFactor'], [.4, .3, .2, .1])
        tint = [.3, .6, .2, .5]
        doc = self.tool.emission_profile({}, {}, {}, asset, [1, 1, 1], base_color_factor=tint)
        self.assertEqual(doc['surface']['materials'][0]['pbrMetallicRoughness'], {'baseColorFactor': tint})
        with self.assertRaises(ValueError):
            self.tool.emission_profile(material, {}, {}, asset, [1, 1, 1], base_color_asset='invalid')

    def test_complete_profile_preserves_special_inputs_and_remaps_dependencies(self):
        import uuid
        identity = str(uuid.uuid4())
        source = {'textures': [{'source': 2}, {'source': 2}], 'samplers': [], 'nodes': [{'name': 'Head'}]}
        material = {'alphaMode': 'MASK', 'doubleSided': True, 'normalTexture': {'index': 1},
                    'extras': {'azureRenderMaterial': {'schemaVersion': 2, 'class': 'face',
                        'faceSdf': {'texture': 0, 'headNode': 'Head'}}}}
        document = self.tool.complete_material_document(material, source, {'2': identity})
        self.assertEqual(document['textures'], {'0': {'asset': identity, 'usage': 'linear'}})
        converted = document['surface']['materials'][0]
        self.assertTrue(converted['doubleSided'])
        self.assertEqual(converted['normalTexture']['index'], 0)
        self.assertEqual(converted['extras']['azureRenderMaterial']['faceSdf']['texture'], 1)
        self.assertEqual(material['normalTexture']['index'], 1)

    def test_complete_outline_mask_preserves_independent_texture_binding(self):
        import uuid
        identity = str(uuid.uuid4())
        source = {'textures': [{'source': 3}, {'source': 3}], 'samplers': []}
        outline = {'schemaVersion': 1, 'mode': 'view-scaled', 'width': .5,
                   'normalSource': 'tangent-uv1', 'depthPrepass': True, 'maskTexture': 0}
        material = {'normalTexture': {'index': 1}, 'extras': {'azureRenderMaterial': {
            'schemaVersion': 2, 'class': 'hair', 'outlineSurface': outline}}}
        document = self.tool.complete_material_document(material, source, {'3': identity})
        converted = document['surface']['materials'][0]['extras']['azureRenderMaterial']['outlineSurface']
        self.assertEqual(converted, {**outline, 'maskTexture': 1})
        self.assertEqual(document['textures'], {'0': {'asset': identity, 'usage': 'linear'}})
        self.assertEqual(len(document['surface']['textures']), 2)
        self.assertEqual(outline['maskTexture'], 0)
        material['extras']['azureRenderMaterial']['outlineSurface']['maskTexture']=0.0
        integral=self.tool.complete_material_document(material,source,{'3':identity})
        self.assertEqual(integral['surface']['materials'][0]['extras']['azureRenderMaterial']['outlineSurface']['maskTexture'],1)
        material['extras']['azureRenderMaterial']['outlineSurface']['maskTexture']=.0000001
        with self.assertRaises(ValueError):self.tool.complete_material_document(material,source,{'3':identity})

    def setUp(self):
        path = (engine_paths.TOOLS / 'cli/assets/convert_material_semantics.py')
        self.assertTrue(path.exists(), 'Material conversion implementation is missing')
        spec = importlib.util.spec_from_file_location('semantics', path)
        self.tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.tool)

    def test_restore_source_recovers_images_lost_by_blender(self):
        import json,hashlib,base64
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);image=root/'source.png';image.write_bytes(b'original-image')
            source=root/'source.gltf';doc={'materials':[{'name':'Face','normalTexture':{'index':0}}],
                'textures':[{'source':0,'sampler':0}],'samplers':[{'wrapS':33071}],'images':[{'uri':'source.png'}]}
            source.write_text(json.dumps(doc));mapping=self.tool.describe(doc)
            mapping['source']={'sha256':hashlib.sha256(source.read_bytes()).hexdigest()}
            result=self.tool.restore_with_source({'materials':[{'name':'Face'}]},mapping,source)
            self.assertEqual(result['materials'][0]['normalTexture']['index'],0)
            self.assertEqual(result['samplers'],doc['samplers'])
            self.assertEqual(base64.b64decode(result['images'][0]['uri'].split(',')[1]),b'original-image')
            self.assertEqual(doc['images'][0]['uri'],'source.png')
            source.write_text('{}')
            with self.assertRaisesRegex(ValueError,'fingerprint'):
                self.tool.restore_with_source({'materials':[{'name':'Face'}]},mapping,source)

    def test_packed_ao_roughness_and_emission_remain_distinct(self):
        source = {'materials': [{'name': 'M', 'pbrMetallicRoughness': {'metallicRoughnessTexture': {'index': 0}},
                 'emissiveTexture': {'index': 1}, 'occlusionTexture': {'index': 2}}],
                 'textures': [{'source': 0}, {'source': 1}, {'source': 2}], 'images': [{}, {}, {}]}
        result = self.tool.describe(source)['materials'][0]
        self.assertEqual(result['channels']['roughness'], {'texture': 0, 'channel': 'g', 'colorSpace': 'linear'})
        self.assertEqual(result['channels']['metallic']['channel'], 'b')
        self.assertEqual(result['channels']['emissive'], {'texture': 1, 'channel': 'rgb', 'colorSpace': 'srgb'})
        self.assertEqual(result['channels']['occlusion_source']['texture'], 2)
        self.assertIn('occlusion_is_style_mask', [loss['code'] for loss in result['losses']])

    def test_metadata_restores_by_stable_slot_after_reorder(self):
        source = {'materials': [{'name': 'Face', 'extras': {'azureRenderMaterial': {'schemaVersion': 1, 'class': 'face'}, 'afterglowHairParameters': [1, 2, 3, 4]}}, {'name': 'Body'}]}
        mapping = self.tool.describe(source)
        exported = {'materials': [{'name': 'Body'}, {'name': 'Face'}]}
        restored = self.tool.restore(exported, mapping)
        self.assertEqual(restored['materials'][1]['extras']['azureRenderMaterial']['class'], 'face')
        self.assertEqual(restored['materials'][1]['extras']['azureSlotId'], 'name:Face')
        self.assertNotIn('extras', exported['materials'][1])

    def test_duplicate_explicit_slots_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            self.tool.describe({'materials': [{'extras': {'azureSlotId': 'same'}}, {'extras': {'azureSlotId': 'same'}}]})

    def test_count_mismatch_and_missing_slot_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'count'):
            self.tool.describe({'materials': []}, expected_count=13)
        with self.assertRaisesRegex(ValueError, 'slot'):
            self.tool.restore({'materials': [{'name': 'Other'}]}, self.tool.describe({'materials': [{'name': 'Original'}]}))

    def test_unknown_texture_reference_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'texture'):
            self.tool.describe({'materials': [{'normalTexture': {'index': 4}}]})

    def test_generic_document_uses_registered_fields_and_uuid_textures(self):
        self.assertTrue(hasattr(self.tool, 'material_document'))
        result = self.tool.material_document({'pbrMetallicRoughness': {'roughnessFactor': .4, 'baseColorTexture': {'index': 2}}},
            {'2': '12345678-1234-1234-1234-123456789abc'})
        self.assertEqual(result['typeId'], 'azure.pbr')
        self.assertEqual(result['parameters']['roughness'], .4)
        self.assertEqual(result['textures']['albedo'], {'asset': '12345678-1234-1234-1234-123456789abc', 'usage': 'albedo'})
        self.assertEqual(len(result['parameters']), 10)

    def test_specialized_profile_and_unresolved_texture_reject_override(self):
        self.assertTrue(hasattr(self.tool, 'material_document'))
        with self.assertRaisesRegex(ValueError, 'specialized'):
            self.tool.material_document({'extras': {'azureRenderMaterial': {'class': 'face'}}}, {})
        with self.assertRaisesRegex(ValueError, 'UUID'):
            self.tool.material_document({'normalTexture': {'index': 0}}, {})

    def test_report_cannot_overwrite_source(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'source.gltf'
            raw = b'{"materials": []}'
            source.write_bytes(raw)
            result = subprocess.run([sys.executable, str((engine_paths.TOOLS / 'cli/assets/convert_material_semantics.py')),
                '--input', str(source), '--output', str(source)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(source.read_bytes(), raw)


if __name__ == '__main__':
    unittest.main()

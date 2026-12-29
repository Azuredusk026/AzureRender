"""Rigid emission animation preserves source geometry, hierarchy and other clips."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import base64
import copy
import json
from pathlib import Path
import struct
import tempfile
import unittest

from cli.assets.bind_rigid_emission_curve import bind_curve, convert


def source():
    return dict(asset=dict(version='2.0'), materials=[dict(name='lamp',emissiveTexture=dict(index=0),
        emissiveFactor=[1,1,1]),dict(name='body')], textures=[dict(source=0)], images=[dict(uri='mask.png')],
        nodes=[dict(mesh=0,translation=[1,2,3]),dict(mesh=0)], scenes=[dict(nodes=[0,1])],
        meshes=[dict(primitives=[dict(material=0,attributes={'POSITION':0,'TEXCOORD_0':1}),
                                  dict(material=1,attributes={'POSITION':0})])],
        animations=[dict(name='pose',channels=[],samplers=[])],buffers=[],accessors=[],bufferViews=[])


def curve():
    return dict(schemaVersion=1,slot='name:lamp',clip='pose',
                keys=[[0,[0.2,0.5,0.1]],[0.5,[1,0.25,0.75]]])


class CurveTests(unittest.TestCase):
    def test_shared_mesh_and_clip(self):
        model=source(); original=copy.deepcopy(model)
        out=bind_curve(model,curve())
        self.assertEqual(model,original)
        self.assertEqual(out['meshes'][0],model['meshes'][0])
        self.assertEqual(len(out['meshes']),4)
        self.assertEqual(out['nodes'][0]['translation'],[1,2,3])
        self.assertEqual(out['materials'][0]['emissiveFactor'],[0,0,0])
        self.assertEqual(out['materials'][1],model['materials'][1])
        self.assertEqual(out['textures'],model['textures'])
        clip=out['animations'][0]; ext='AZURE_node_opacity'
        channels=clip['extensions'][ext]['channels']
        self.assertEqual(len(clip['samplers']),3)
        self.assertEqual(len(channels),6)
        for c in channels:
            s=clip['samplers'][c['sampler']]
            self.assertEqual(s['interpolation'],'LINEAR')
            a=out['accessors'][s['output']]
            view=out['bufferViews'][a['bufferView']]
            data=base64.b64decode(out['buffers'][view['buffer']]['uri'].split(',')[1])
            col=struct.unpack_from('<2f',data,view['byteOffset'])
            for i in range(2):
                self.assertAlmostEqual(col[i],curve()['keys'][i][1][c['sampler']])
        for original_node in out['nodes'][:2]:
            self.assertEqual(len(original_node['children']),3)
        self.assertNotIn('emissiveTexture',out['materials'][0])
        self.assertEqual(len(out['buffers']),1)

    def test_new_clip_and_invalid_input(self):
        model=source(); cfg=curve();cfg['clip']='lighting'
        self.assertEqual(bind_curve(model,cfg)['animations'][0],model['animations'][0])
        for key,value in [('slot','bad'),('keys',[[0,[0,0,0]],[0,[1,1,1]]]),
                          ('keys',[[0,[0,0,0]],[1,[1,-1,1]]]),
                          ('keys',[[0,[0,0,0]],[1,[1,float('nan'),1]]])]:
            with self.subTest(key=key,value=value),self.assertRaises(ValueError):
                bind_curve(model,dict(cfg,**{key:value}))
        for field,value in [('skin',0),('weights',[1])]:
            invalid=copy.deepcopy(model);invalid['nodes'][1][field]=value
            with self.assertRaises(ValueError):bind_curve(invalid,cfg)

    def test_hdr_and_existing_fades(self):
        cfg=curve()
        cfg['keys'][1][1][0]=2.5
        out=bind_curve(source(),cfg)
        profile=out['materials'][2]['extras']['azureRenderMaterial']['surface']
        self.assertEqual(profile['tint'],[2.5,0,0,1])
        self.assertAlmostEqual(out['nodes'][2]['extensions']['AZURE_node_opacity']['opacity'],0.08)
        model=source()
        model['animations'][0]['extensions']={
            'AZURE_node_opacity':{'schemaVersion':1,'channels':[{'node':0,'sampler':0}]}}
        with self.assertRaises(ValueError):
            bind_curve(model,cfg)

    def test_reject_ambiguous_or_unsupported_binding(self):
        for change in ('clip','morph','uv','transparent','precision','slot'):
            with self.subTest(change=change):
                model=source()
                cfg=curve()
                if change=='clip':model['animations']*=2
                if change=='morph':model['meshes'][0]['primitives'][0]['targets']=[{'POSITION':0}]
                if change=='uv':model['materials'][0]['emissiveTexture']['texCoord']=1
                if change=='transparent':model['materials'][0]['alphaMode']='BLEND'
                if change=='precision':cfg['keys'] += [[0.500000001,[0,0,0]]]
                if change=='slot':model['materials'][1]['extras']={'azureSlotId':'name:lamp/emission-r'}
                with self.assertRaises(ValueError):
                    bind_curve(model,cfg)

    def test_protect_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/'source.gltf';src.write_text(json.dumps(source()))
            cfg=p/'curve.json';cfg.write_text(json.dumps(curve()))
            dst=p/'out.gltf';convert(src,cfg,dst);snapshot=dst.read_bytes()
            with self.assertRaises(ValueError):convert(src,cfg,dst)
            with self.assertRaises(ValueError):convert(src,cfg,src)
            self.assertEqual(dst.read_bytes(),snapshot)

if __name__=='__main__':
    unittest.main()

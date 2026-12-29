"""Checks for the source-bound full native grading candidate generator."""
import importlib.util
from pathlib import Path
import unittest
import numpy as np
import tempfile
import json
import struct
import subprocess
import sys
import hashlib


class NativeColorGradingTests(unittest.TestCase):
    def test_captured_cli_receipt_is_reopenable_json(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);payload=(np.arange(32,dtype=np.float16)/32).astype('<f2').tobytes()
            source=root/'strip.bin';source.write_bytes(payload);receipt=root/'capture.json';output=root/'captured.azlut'
            metadata=dict(complete=True,format='R16G16B16A16_FLOAT',width=4,height=2,depth=1,mip=0,slice=0,sample=0,
                bytes=len(payload),sha256=hashlib.sha256(payload).hexdigest(),eid=17,rid='fixture-resource')
            receipt.write_text(json.dumps(dict(ok=True,data=metadata)))
            command=[sys.executable,str(Path(__file__).resolve().parents[1]/'archive/endfield_native/color_grading.py'),'--captured-strip',str(source),'--capture-receipt',str(receipt),'--output',str(output)]
            subprocess.run(command,check=True,capture_output=True)
            result=json.loads(output.with_suffix('.receipt.json').read_text(encoding='utf-8'))
            self.assertEqual(result['evidenceStatus'],'runtime-captured')
            self.assertEqual(result['outputSha256'],hashlib.sha256(output.read_bytes()).hexdigest())
            raw=output.read_bytes();length=struct.unpack_from('<I',raw,8)[0]
            np.testing.assert_array_equal(np.frombuffer(raw[12+length:],dtype='<f4'),np.frombuffer(payload,dtype='<f2').astype('<f4'))
            self.assertEqual(json.loads(raw[12:12+length])['source']['evidence'],2)

    def module(self):
        path = Path(__file__).resolve().parents[1] / "archive/endfield_native/color_grading.py"
        self.assertTrue(path.is_file(), "Full native matrix and grading-chain candidate generator is required")
        spec=importlib.util.spec_from_file_location("native_color_grading",path)
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        return module

    def test_log_decode_and_complete_chain(self):
        m=self.module();p=m.neutral_candidate_parameters()
        decoded=m.decode_logc3(np.array([0.,.39100704,1.]))
        self.assertAlmostEqual(decoded[1],.18,places=6)
        self.assertTrue(decoded[0]<0 and decoded[2]>50)
        points=np.array([[0,0,0],[.18,.18,.18],[2,.1,.3],[10,1,.01]])
        result,trace=m.evaluate_native_chain(points,p,return_trace=True)
        self.assertEqual(result.shape,points.shape)
        self.assertTrue(np.isfinite(result).all())
        self.assertTrue(((result>=0)&(result<=1)).all())
        required={"white_balance","aces_ap1","contrast_filter","split_tone","channel_mixer",
                  "shadows_midtones_highlights","lift_gamma_gain","hue_saturation","master_rgb_curves","aces_modified","output_matrix","highlight_normalization"}
        self.assertEqual(set(trace),required)
        self.assertFalse(np.allclose(result[2],m.modified_aces_curve(points[2])),"Native output includes matrix transforms and the complete chain")

    def test_authored_controls_and_validation(self):
        m=self.module();p=m.neutral_candidate_parameters()
        points=np.array([[.2,.1,.05],[.5,.8,.2]])
        baseline=m.evaluate_native_chain(points,p)
        p["_ChannelMixerRed"]=[0,1,0]
        self.assertFalse(np.allclose(baseline,m.evaluate_native_chain(points,p)))
        p=m.neutral_candidate_parameters();p["_HueSatCon"]=[0,0,1]
        result=m.evaluate_native_chain(points,p)
        self.assertLess(np.max(np.abs(result[:,0]-result[:,1])),.002)
        p=m.neutral_candidate_parameters();p["_Gamma"]=[float("nan"),1,1]
        with self.assertRaises(ValueError):m.evaluate_native_chain(points,p)
        with self.assertRaises(ValueError):m.evaluate_native_chain(points,{})
        with self.assertRaises(ValueError):m.build_candidate_lattice(65)

    def test_portable_binary_and_candidate_receipt(self):
        m=self.module();pixels,receipt=m.build_candidate_lattice(4)
        self.assertEqual(pixels.shape,(4,16,4))
        self.assertEqual(receipt["evidenceStatus"],"candidate")
        self.assertTrue(receipt["remainingUnknowns"])
        with tempfile.TemporaryDirectory() as root:
            path=Path(root)/"candidate.azlut"
            m.write_azlut(path,pixels,"unit-test-source-sha256")
            raw=path.read_bytes();self.assertEqual(raw[:8],b"AZLUT001")
            length=struct.unpack("<I",raw[8:12])[0];header=json.loads(raw[12:12+length])
            self.assertEqual(header["inputDomain"],"logc3-full-log")
            self.assertEqual(header["source"]["evidence"],1)
            recovered=np.frombuffer(raw[12+length:],dtype="<f4").reshape(pixels.shape)
            np.testing.assert_array_equal(recovered,pixels)

    def test_captured_half_float_strip_and_provenance(self):
        import hashlib
        m=self.module();pixels=np.arange(32,dtype='<f2').reshape(2,4,4)/32;payload=pixels.astype('<f2').tobytes()
        metadata={'complete':True,'format':'R16G16B16A16_FLOAT','width':4,'height':2,'depth':1,
            'mip':0,'slice':0,'sample':0,'bytes':len(payload),'sha256':hashlib.sha256(payload).hexdigest(),'eid':17,'rid':'ResourceId::7'}
        decoded=m.decode_captured_strip(payload,metadata);np.testing.assert_array_equal(decoded,pixels.astype('<f4'))
        with tempfile.TemporaryDirectory() as root:
            path=Path(root)/'captured.azlut';m.write_azlut(path,decoded,metadata['sha256'],evidence=2)
            raw=path.read_bytes();length=struct.unpack('<I',raw[8:12])[0]
            self.assertEqual(json.loads(raw[12:12+length])['source']['evidence'],2)
        for key,value in [('complete',False),('width',5),('depth',2),('format','R8G8B8A8_UNORM'),('sha256','wrong'),('bytes',0),('mip',1)]:
            with self.assertRaises(ValueError):m.decode_captured_strip(payload,dict(metadata,**{key:value}))


if __name__ == "__main__":
    unittest.main()

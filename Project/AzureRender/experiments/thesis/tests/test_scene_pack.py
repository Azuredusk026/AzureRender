"""Offline contract tests. THESIS_ASSETS enables the pinned source integration test."""
from hashlib import sha256
import importlib.util
import json
import os
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
ASSETS = os.getenv('THESIS_ASSETS')
spec = importlib.util.spec_from_file_location('scene_pack', ROOT / 'tools/scene_pack.py')
pack = importlib.util.module_from_spec(spec)
try:
    spec.loader.exec_module(pack)
except ModuleNotFoundError as exc:
    if exc.name not in ('PIL', 'numpy') or ASSETS:
        raise
    raise unittest.SkipTest('scene conversion requires Pillow and NumPy') from exc


class SceneTests(unittest.TestCase):
    def test_reject_unpinned_bytes(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / 'FlightHelmet/FlightHelmet.gltf'
            path.parent.mkdir()
            path.write_bytes(b'{}')
            with self.assertRaisesRegex(ValueError, 'SHA-256'):
                pack.read_input(Path(tmp), 'FlightHelmet', {'FlightHelmet.gltf': '0' * 64},
                                'FlightHelmet.gltf')

    def test_missing_normal(self):
        mesh = dict(name='testMesh', primitives=[dict(attributes={'POSITION': 0, 'TEXCOORD_0': 1})])
        with self.assertRaisesRegex(ValueError, 'testMesh.*NORMAL'):
            pack.primitive({}, b'', mesh, 0, None, 1)

    @unittest.skipUnless(ASSETS, 'set THESIS_ASSETS for full FlightHelmet conversion')
    def test_helmet(self):
        with TemporaryDirectory() as tmp:
            target = Path(tmp)
            pack.helmet(Path(ASSETS), target, False)
            scene = (target / 'helmet.scene').read_bytes()
            meta = json.loads((target / 'helmet.json').read_text())
            self.assertEqual(meta['sha256'], sha256(scene).hexdigest())
            self.assertEqual(struct.unpack_from('<8I', scene), (0x31505946, 1, 1, 54956, 281958, 5, 1024, 0))
            self.assertEqual(struct.unpack_from('<5I', scene, 32), (59040, 72534, 24408, 60288, 65688))
            self.assertEqual(len(scene), 52 + 4 * 281958 + 5 * 1024**2 * 4 + 54956 * 36)
            vertices = pack.np.frombuffer(scene, dtype='<f4', offset=len(scene) - 54956 * 36).reshape(-1, 9)
            pack.np.testing.assert_allclose(pack.np.linalg.norm(vertices[:, 3:6], axis=1), 1, atol=1e-6)
            pack.np.testing.assert_allclose(pack.np.ptp(vertices[:, :3], axis=0).max(), 2, atol=1e-6)
            self.assertEqual(set(vertices[:, 8]), set(range(5)))
            self.assertEqual(len({b['baseColor'] for b in meta['batches']}), 4)

    @unittest.skipUnless(ASSETS, 'set THESIS_ASSETS for missing texture test')
    def test_missing_texture(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            # Only copy the license, geometry and glTF. Leave all base colors absent.
            for name in pack.HELMET:
                if not name.endswith('.png'):
                    path = root / 'FlightHelmet' / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes((Path(ASSETS) / 'FlightHelmet' / name).read_bytes())
            with self.assertRaisesRegex(ValueError, 'Hose_low.*baseColorTexture.*RubberWoodMat_BaseColor.png'):
                pack.helmet(root, root, False)
            self.assertFalse((root / 'helmet.scene').exists())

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

    def test_slerp_shortest_path(self):
        np = pack.np
        identity = np.array([0., 0., 0., 1.])
        np.testing.assert_allclose(pack.slerp(identity, -identity, .5), identity)
        z_turn = np.array([0., 0., 1., 0.])
        np.testing.assert_allclose(pack.slerp(identity, z_turn, .5), (identity + z_turn) / np.sqrt(2))

    @unittest.skipUnless(ASSETS and (Path(ASSETS) / 'Fox').is_dir(), 'requires pinned Fox inputs')
    def test_fox_bind_and_replay(self):
        np = pack.np
        source = Path(ASSETS) / 'Fox/glTF'
        gltf = json.loads((source / 'Fox.gltf').read_bytes())
        skin, = gltf['skins']
        matrices = pack.pose_matrices(gltf['nodes'], [], 0)[skin['joints']]
        bind = pack.accessor(gltf, (source / 'Fox.bin').read_bytes(), skin['inverseBindMatrices'])
        error = matrices @ bind.reshape(-1, 4, 4).transpose(0, 2, 1) - np.eye(4)
        np.testing.assert_allclose(error, 0, atol=1e-5)

        with TemporaryDirectory() as tmp:
            target = Path(tmp)
            pack.fox(Path(ASSETS), target, False)
            scene = (target / 'fox.scene').read_bytes()
            meta = json.loads((target / 'fox.json').read_bytes())
            self.assertEqual(struct.unpack_from('<9I', scene), (0x31505946, 1, 35, 1728, 1728, 1, 1024, 0, 1728))
            self.assertEqual(meta['stepSeconds'], 1 / 30)
            self.assertEqual(meta['animation'], 'Run')
            self.assertEqual(meta['sha256'], sha256(scene).hexdigest())
            poses = np.frombuffer(scene, '<f4', offset=36 + 4 * (1728 + 1024**2)).reshape(35, 1728, 9)
            np.testing.assert_allclose(np.linalg.norm(poses[:, :, 3:6], axis=2), 1, atol=1e-6)
            self.assertEqual(len({poses[k].tobytes() for k in meta['bookmarks']}), 4)
            self.assertTrue(np.all(np.ptp(poses[:, :, 0], axis=1) > 1.8))
            self.assertLess(np.max(np.linalg.norm(poses[0, :, :3] - poses[-1, :, :3], axis=1)), 0.06)
            pack.fox(Path(ASSETS), target, False)
            self.assertEqual(scene, (target / 'fox.scene').read_bytes())

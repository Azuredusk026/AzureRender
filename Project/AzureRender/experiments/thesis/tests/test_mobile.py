"""Android transport and capability fixtures. No timings or performance samples."""
import hashlib
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
from mobile import Mobile, environment, qualify, smoke, PAYLOAD


def fixture():
    # Extend the archived query with synthetic scene capabilities for negative tests.
    gpu = json.loads((ROOT/'evidence/2026-12-19-pixel7/cap.json').read_bytes())['devices'][0]
    next(item for item in gpu['formats'] if item['name'] == 'toon')['usage'] = 21
    gpu['formats'].append(dict(name='texture', usage=6, format=43, supported=True,
                               layers=5, maxWidth=1024, maxHeight=1024, sampleCounts=1))
    return gpu


class MobileTests(unittest.TestCase):
    def test_unsupported_drlr_and_scene(self):
        qualify(fixture())
        for key, value in (('dynamicRenderingLocalRead', False),
                           ('localReadDeviceCreationResult', -8)):
            with self.subTest(key=key), self.assertRaisesRegex(RuntimeError, 'DRLR'):
                qualify(dict(fixture(), **{key: value}))
        for key, value in (('usage', 4), ('layers', 4), ('sampleCounts', 2), ('maxWidth', 256)):
            with self.subTest(key=key), self.assertRaisesRegex(RuntimeError, 'texture'):
                gpu = fixture()
                gpu['formats'][-1][key] = value
                qualify(gpu)

    def test_unsupported_device_records_reason(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            for key in PAYLOAD:
                (root/key).parent.mkdir(parents=True, exist_ok=True)
                (root/key).write_bytes(b'fixture')
            digest = hashlib.sha256(b'fixture').hexdigest()
            (root/'scenes/helmet.json').write_text(json.dumps(
                dict(model='FlightHelmet', sha256=digest)))
            cap = dict(devices=[dict(fixture(), dynamicRenderingLocalRead=False)])
            deployed = '\n'.join(f'{digest}  {key}' for key in PAYLOAD)
            host = Mobile('fixture', root)
            host.adb = Mock(return_value='device')
            host.shell = Mock(side_effect=['arm64-v8a', '35', '', '', deployed, '',
                                           json.dumps(cap), 'fixture', 'fixture', ''])
            with self.assertRaisesRegex(RuntimeError, 'DRLR'):
                smoke(host, root/'rejected')
            record = json.loads((root/'rejected/smoke.json').read_bytes())
            self.assertEqual((record['status'], record['runs']), ('failed', []))
            self.assertIn('DRLR', record['reason'])
            self.assertFalse(host.owned)
            self.assertFalse(any('./benchmark ' in c.args[0] for c in host.shell.call_args_list))

    def test_environment_units_and_missing_sensor(self):
        battery = 'AC powered: false\nUSB powered: true\nWireless powered: false\ntemperature: 319'
        sample = environment(battery, 'Thermal Status: 0', '/sys/class/devfreq/gpu/cur_freq 500000000')
        self.assertEqual((sample['power'], sample['clock'], sample['temperature']), ('USB', 500, 31.9))
        self.assertIsNone(environment(battery, 'Thermal Status: 3', '')['clock'])
        with self.assertRaisesRegex(RuntimeError, 'thermal'):
            environment(battery, 'access denied', '')

    def test_adb_uses_selected_serial(self):
        with patch('mobile.subprocess.run', return_value=Mock(returncode=0, stdout='device\n')) as run:
            self.assertEqual(Mobile('chosen', '.').adb('get-state'), 'device')
            self.assertEqual(run.call_args.args[0], ['adb', '-s', 'chosen', 'get-state'])

    def test_run_contract(self):
        with TemporaryDirectory() as tmp:
            host = Mobile('fixture', tmp)
            host.adb = Mock()
            with self.assertRaisesRegex(RuntimeError, 'not qualified'):
                host.run('traditional', 'A', 1920, 1080, 30, 60, tmp)
            host.ready = True
            for path, group in [('traditional', 'B'), ('traditional', 'D'), ('unknown', 'C')]:
                with self.assertRaises(ValueError):
                    host.run(path, group, 1920, 1080, 30, 60, tmp)
            host.adb.assert_not_called()
            host.run('subpasses', 'B', 1920, 1080, 30, 60, tmp)
            calls = host.adb.call_args_list
            self.assertIn('--path subpasses --group B', calls[0].args[1])
            self.assertEqual([Path(c.args[-1]).name for c in calls if c.args[0] == 'pull'],
                             ['run.json', 'image.rgba'])
            (Path(tmp)/'run.json').touch()
            with self.assertRaises(FileExistsError):
                host.run('subpasses', 'B', 1920, 1080, 30, 60, tmp)


if __name__ == '__main__':
    unittest.main()

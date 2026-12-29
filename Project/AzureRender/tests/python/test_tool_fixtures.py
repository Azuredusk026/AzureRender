"""Verify authoring and rendering fixtures without importing a test program."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import engine_paths
from narrative_playback import value
from project_data import component, digest, read, save
from validation_endpoint import exchange


class ToolFixtureTests(unittest.TestCase):
    def test_envelopes_and_utf8(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "场景.json"
            data = component("sample.label", {"title": "风向"}, 2)
            save(path, data)
            self.assertEqual(read(path), {"type": "sample.label", "version": 2, "data": {"title": "风向"}})
            self.assertIn("风向", path.read_text(encoding="utf8"))
            self.assertEqual(digest(path), hashlib.sha256(path.read_bytes()).hexdigest())

    def test_session_uses_project_startup_and_explicit_overrides(self):
        from fixtures.player_session import startup_level

        with tempfile.TemporaryDirectory() as folder:
            descriptor = Path(folder) / "project.azureproject"
            save(descriptor, {"startupScene": "world:/plaza.azurelevel"})
            self.assertEqual(startup_level(descriptor, None), "world:/plaza.azurelevel")
            self.assertEqual(startup_level(descriptor, "dst:/river.azurelevel"), "dst:/river.azurelevel")
            save(descriptor, {})
            with self.assertRaises(KeyError):
                startup_level(descriptor, None)

    def test_player_session_validates_state_after_input(self):
        from fixtures.player_session import PlayerSession
        from unittest.mock import Mock, call

        state = {"scriptErrors": [], "presentationErrors": [], "loadError": ""}
        observe = Mock()
        with patch("fixtures.player_session.NativeWindow"), patch("fixtures.player_session.exchange") as send:
            session = PlayerSession(Mock(pid=21), {}, "session", None, None, (), observe)
            send.side_effect = [
                {"passed": True, "value": {"clicked": "settings"}},
                {"passed": True},
                {"passed": True, "value": json.dumps(state)},
            ]
            session.click("settings")
            self.assertEqual(send.call_args_list, [
                call({}, "session", {"op": "input", "domain": "game-ui",
                                     "event": {"action": "click", "target": "settings"}}),
                call({}, "session", {"op": "wait-frames", "frames": 4}),
                call({}, "session", {"op": "query", "name": "game.state"}),
            ])
            observe.assert_called_once_with(state)
            for key in state:
                with self.subTest(field=key), self.assertRaises(AssertionError):
                    session.state(json.dumps(dict(state, **{key: ["failure"]})))

    def test_optimized_session_keeps_capture_exit_and_failure_checks(self):
        program = """
from pathlib import Path
import sys
from unittest.mock import Mock, patch
sys.path.insert(0, sys.argv[1])
from fixtures.player_session import PlayerSession
with patch('fixtures.player_session.NativeWindow'):
    process = Mock(pid=200)
    process.wait.return_value = 0
    session = PlayerSession(process, {}, 'local', Path.cwd(), Path.cwd(), (), None)
    session.check = Mock(return_value={'audioStarts': 0})
    session.call = Mock(side_effect=[{'scheduled': False}, {'clicked': 'exit'}])
    try:
        session.screenshot()
    except AssertionError:
        pass
    else:
        raise RuntimeError('Failed capture accepted')
    session.finish(0, 'exit')
    if [call.args[0] for call in session.call.call_args_list] != ['screenshot', 'input']:
        raise RuntimeError('Host operations skipped')
    process.wait.assert_called_once_with(timeout=45)
    session.request = Mock(return_value={'passed': False, 'code': 'Rejected'})
    try:
        session.click('blocked')
    except AssertionError:
        pass
    else:
        raise RuntimeError('Rejected click accepted')
"""
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run([sys.executable, "-I", "-B", "-O", "-c", program, str(engine_paths.TOOLS)],
                                    cwd=folder, capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_request_envelope_and_limit(self):
        endpoint = {"address": "127.0.0.1", "port": 15000}
        with patch("validation_endpoint.socket.create_connection") as connect:
            client = connect.return_value.__enter__.return_value
            stream = client.makefile.return_value.__enter__.return_value
            stream.readline.return_value = b'{"ok":true}\n'
            request = {"command": "get"}
            self.assertEqual(exchange(endpoint, "fixture", request, io_timeout=5), {"ok": True})
            self.assertEqual(request, {"command": "get"})
            wire, = client.sendall.call_args.args
            self.assertTrue(wire.endswith(b"\n"))
            self.assertEqual(json.loads(wire), dict(request, schemaVersion=1, token="fixture"))
            client.settimeout.assert_called_once_with(5)
            stream.readline.return_value = b" " * (1024 * 1024 + 1)
            with self.assertRaisesRegex(ValueError, "exceeded"):
                exchange(endpoint, "fixture", request)

    def test_script_snapshot_requires_a_unique_field(self):
        row = dict(name="item", group="bag", count=2)
        self.assertEqual(value({"fields": [row]}, "bag", "item"), row)
        for fields in ([], [row, row]):
            with self.assertRaises(AssertionError):
                value({"fields": fields}, "bag", "item")

    def test_isolated_asset_and_render_inputs(self):
        # The optimized interpreter omits assertions. Generators still have to
        # create the complete project and write its graph and driver.
        program = """
import json
from pathlib import Path
import sys
sys.path.insert(0, sys.argv[1])
from fixtures import bound_animation, cube_probe, hair_integral, height_fog, reflection_camera
import numpy as np
project = bound_animation.prepare(Path.cwd())
assets = project.parent / 'assets'
if not (assets / 'action-driver.lua').is_file() or not (assets / 'operator.json').is_file():
    raise RuntimeError('Missing generated binding')
if any(n.startswith('test_') for n in sys.modules):
    raise RuntimeError('Tool imported a test executable')
errors = cube_probe.observation_errors(np.array([0,255],dtype=np.uint8), np.array([0.,1.]))
print(json.dumps([project.name, errors['maximumOutputByteDelta'], height_fog.analytic_settings('height-only')['aerial']]))
"""
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run([sys.executable, "-I", "-B", "-O", "-c", program, str(engine_paths.TOOLS)],
                                    cwd=folder, capture_output=True, text=True, timeout=40)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(result.stdout.splitlines()[-1]), ["project.azureproject", 0, None])


if __name__ == "__main__":
    unittest.main()

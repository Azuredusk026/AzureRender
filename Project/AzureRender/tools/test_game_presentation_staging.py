"""Exercise the staging sequence used by the Vulkan presentation replay."""
import json
from pathlib import Path
import tempfile
import unittest

import test_game_presentation as presentation


class PresentationStagingTests(unittest.TestCase):
    def test_staging_keeps_project_metadata_and_enters_with_a_fresh_cache(self):
        from replay_project import stage_replay_project

        fixtures = Path(__file__).resolve().parents[1] / 'build' / 'maintenance' / 'tests'
        fixtures.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=fixtures) as temporary:
            workspace = Path(temporary)
            source = workspace / 'source'
            metadata = source / '.azure'
            cache = metadata / 'cache'
            cache.mkdir(parents=True)
            (cache / 'external-cache').write_bytes(b'owned by the source project')
            (metadata / 'settings.json').write_text('{}', encoding='utf-8')
            dest = workspace / 'staged'

            self.assertEqual(stage_replay_project(source, dest), dest)
            self.assertFalse((dest / '.azure/cache').exists())
            self.assertEqual((dest / '.azure/settings.json').read_text(encoding='utf-8'), '{}')
            self.assertEqual((cache / 'external-cache').read_bytes(), b'owned by the source project')
            with self.assertRaises(FileExistsError):
                stage_replay_project(source, dest)

    def test_replays_share_one_isolated_project_and_reapply_the_authored_level(self):
        fixtures = Path(__file__).resolve().parents[1] / 'build' / 'maintenance' / 'tests'
        fixtures.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=fixtures) as temporary:
            workspace = Path(temporary)
            source = workspace / 'source'
            assets = source / 'assets'
            assets.mkdir(parents=True)
            level_path = assets / 'courtyard.azurelevel'
            authored = {'nodes': [{'id': 'hero', 'components': {
                'azure.script': {}, 'azure.character': {}, 'azure.animator': {'data': {'state': 'seed'}},
                'azure.game-ui': {'data': {'enabled': False}}}}]}
            level_path.write_text(json.dumps(authored), encoding='utf-8')
            old_cache = source / '.azure' / 'cache'
            old_cache.mkdir(parents=True)
            (old_cache / 'source-only').write_bytes(b'outside the replay')
            destination = workspace / 'replay'
            destination.mkdir()

            replays = presentation.staged_replays(source, destination)
            name, ui, game = next(replays)
            self.assertEqual((name, ui), ('idle', True))
            runtime_cache = game / '.azure' / 'cache'
            self.assertFalse(runtime_cache.exists())
            runtime_cache.mkdir(parents=True)
            generated = runtime_cache / 'generated'
            generated.write_bytes(b'first player output')
            variant = game / 'assets' / level_path.name
            emitted = json.loads(variant.read_bytes())
            emitted['unrelatedRuntimeChange'] = True
            variant.write_text(json.dumps(emitted), encoding='utf-8')

            for expected_name, expected_ui, expected_state in (('run', True, 'run'), ('no-ui', False, 'idle')):
                next_name, next_ui, next_game = next(replays)
                self.assertEqual((next_name, next_ui, next_game), (expected_name, expected_ui, game))
                self.assertEqual(generated.read_bytes(), b'first player output')
                updated = json.loads(variant.read_bytes())
                self.assertNotIn('unrelatedRuntimeChange', updated)
                components = updated['nodes'][0]['components']
                self.assertNotIn('azure.script', components)
                self.assertNotIn('azure.character', components)
                self.assertEqual(components['azure.animator']['data']['state'], expected_state)
                self.assertEqual(components['azure.game-ui']['data']['enabled'], expected_ui)

            self.assertEqual(list(replays), [])
            self.assertEqual(list(destination.iterdir()), [game])
            self.assertEqual(json.loads(level_path.read_bytes()), authored)
            self.assertEqual((old_cache / 'source-only').read_bytes(), b'outside the replay')


if __name__ == '__main__':
    unittest.main()

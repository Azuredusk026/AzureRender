"""Exercise a branch-local managed run while its volume is under pressure."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import artifact_budget as budget
import artifact_cleanup as cleanup
import artifact_maintenance as maintenance


class WorktreeAdmissionTests(unittest.TestCase):
    def test_direct_import_admits_three_gib_when_capacity_is_available(self):
        gib = 2**30
        for free in (2, 3, 149, 150, 175, 200):
            with self.subTest(freeGiB=free):
                result = budget.evaluate(total=1024*gib, free=free*gib, used=0, planned=3*gib)
                self.assertEqual(result['allowed'], free >= 3)
                self.assertEqual(result['reasons'], [] if free >= 3 else ['insufficient-space'])

    def test_managed_write_uses_local_index_and_shared_pressure_request(self):
        fixtures = Path(__file__).resolve().parents[1] / 'build/maintenance/tests'
        fixtures.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=fixtures) as directory:
            root = Path(directory)
            repo = root / 'repo'
            linked = root / 'linked'
            subprocess.run(['git', 'init', '-q', str(repo)], check=True)
            subprocess.run(['git', '-C', str(repo), '-c', 'user.name=test',
                            '-c', 'user.email=test@localhost', 'commit', '-q',
                            '--allow-empty', '-m', 'fixture'], check=True)
            subprocess.run(['git', '-C', str(repo), 'worktree', 'add', '-q',
                            '--detach', str(linked)], check=True)
            primary, local = [tree / 'Project/AzureRender/build' for tree in (repo, linked)]
            primary.mkdir(parents=True)
            (local / 'runs').mkdir(parents=True)
            source = local / 'runs/input'
            maintenance.create_run(local, source, dict(plannedBytes=1))
            gib = 2**30
            usage = type(shutil.disk_usage(local))(1000*gib, 851*gib, 149*gib)
            with patch('shutil.disk_usage', return_value=usage):
                args = ['cleanup', '--new-run', 'consumer', '--input-run', source.name,
                        '--planned-bytes', str(3*gib)]
                with patch.object(cleanup, 'BUILD', local), patch.object(sys, 'argv', args):
                    output = StringIO()
                    with redirect_stdout(output):
                        cleanup.main()
                run = Path(output.getvalue().strip())
                self.assertEqual(run.parent, local / 'runs')
                admitted = json.loads((run / 'budget.json').read_bytes())
                self.assertTrue(admitted['allowed'])
                request = admitted['pressure']['requestId']
                self.assertTrue(request)
                self.assertEqual(budget.check(primary, planned=0)['pressure']['requestId'], request)
                report = maintenance.guarded_run(local, run.name,
                                                 [sys.executable, '-B', '-c', 'print(1)'], timeout=10)
                self.assertEqual(report['exitCode'], 0)
                self.assertEqual(report['status'], 'exited')
                self.assertEqual(budget.check(local, planned=150*gib)['reasons'], ['insufficient-space'])
                with maintenance.database(local) as db:
                    records = maintenance.rows(db)
                self.assertEqual(records[run.name]['inputs'], [source.name])
                self.assertIn(source.name, maintenance.protected_names(records))
                with maintenance.database(primary) as db:
                    self.assertNotIn(run.name, maintenance.rows(db))

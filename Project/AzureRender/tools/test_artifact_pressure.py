"""Exercise shared low-space pressure without filling a developer volume."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import artifact_budget as budget
import artifact_maintenance as maintenance
import artifact_pressure as pressure


class PressureTests(unittest.TestCase):
    def setUp(self):
        base = Path(__file__).resolve().parents[1] / 'build/maintenance/tests'
        base.mkdir(parents=True, exist_ok=True)
        fixture = tempfile.TemporaryDirectory(dir=base)
        self.addCleanup(fixture.cleanup)
        self.root = Path(fixture.name)
        self.build = self.root / 'build'
        self.build.mkdir()
        self.free = pressure.LOW
        usage = type(shutil.disk_usage(base))
        disk = patch('shutil.disk_usage', side_effect=lambda _: usage(1000*2**30, 1000*2**30-self.free, self.free))
        disk.start()
        self.addCleanup(disk.stop)

    def test_strict_boundaries_and_budget_independence(self):
        self.assertFalse(pressure.observe(self.build)['active'])
        self.free -= 1
        admitted = budget.check(self.build, planned=20*2**30)
        self.assertTrue(admitted['allowed'])
        request = admitted['pressure']['requestId']
        self.assertTrue(request)
        for self.free in (pressure.LOW, pressure.HIGH-1, pressure.HIGH):
            observed = pressure.observe(self.build)
            self.assertEqual(observed['requestId'], request)
            self.assertTrue(observed['active'])
        self.free += 1
        self.assertFalse(pressure.observe(self.build)['active'])
        self.free = pressure.LOW-1
        self.assertNotEqual(pressure.observe(self.build)['requestId'], request)
        self.assertFalse(budget.check(self.build, planned=self.free+1)['allowed'])

    def test_foreground_monitor_registers_pressure_and_allows_child(self):
        self.free = pressure.LOW-1
        root = self.build/'runs'/'monitor'
        root.parent.mkdir()
        maintenance.create_run(self.build,root,dict(plannedBytes=128))
        result = maintenance.guarded_run(self.build,root.name,[sys.executable,'-c',"print('done')"])
        self.assertEqual(result['exitCode'],0)
        self.free = pressure.LOW+1
        self.assertTrue(pressure.observe(self.build)['active'])

    @unittest.skipUnless(os.name == 'nt', 'Windows extended drive paths')
    def test_observation_reads_existing_request_with_extended_drive_path(self):
        self.free = pressure.LOW - 1
        request = pressure.observe(self.build)['requestId']
        extended = Path('\\\\?\\' + str(pressure.state_path(self.build)))
        with patch.object(pressure, 'state_path', return_value=extended):
            self.assertEqual(pressure.observe(self.build)['requestId'], request)

    def test_linked_worktrees_share_one_request(self):
        repo = self.root / 'repo'
        linked = self.root / 'linked'
        subprocess.run(['git','init','--quiet',str(repo)],check=True)
        subprocess.run(['git','-C',str(repo),'-c','user.name=fixture','-c','user.email=fixture@localhost','commit','--quiet','--allow-empty','-m','fixture'],check=True)
        subprocess.run(['git','-C',str(repo),'worktree','add','-q','--detach',str(linked)],check=True)
        builds = [root/'Project/AzureRender/build' for root in (repo, linked)]
        for path in builds:
            path.mkdir(parents=True)
        self.free -= 1
        with ThreadPoolExecutor(max_workers=4) as workers:
            results = list(workers.map(pressure.observe, builds*3))
        self.assertEqual(len({r['requestId'] for r in results}), 1)
        self.assertTrue(all(r['sharedBuild'] == str(builds[0]) for r in results))

    def test_recovery_stops_after_first_batch_above_high(self):
        self.free -= 1
        def batch(*args, **kwargs):
            self.free = pressure.HIGH + 1
            return dict(items=[dict(logicalBytes=9)],status='completed')
        with patch.object(maintenance, 'active_processes', return_value=[]), patch.object(maintenance,'maintain',side_effect=batch) as clean:
            result = pressure.recover(self.build)
        self.assertEqual(clean.call_count, 1)
        self.assertFalse(result['active'])

    def test_equal_to_high_continues_until_strictly_above(self):
        self.free -= 1
        samples = iter([pressure.HIGH, pressure.HIGH + 1])
        def batch(*args, **kwargs):
            self.free = next(samples)
            return dict(items=[dict(logicalBytes=1)], status='completed')
        with patch.object(maintenance,'active_processes',return_value=[]), patch.object(maintenance,'maintain',side_effect=batch) as clean:
            result = pressure.recover(self.build)
        self.assertEqual(clean.call_count, 2)
        self.assertFalse(result['active'])

    def test_busy_owner_defers_without_losing_request(self):
        self.free -= 1
        observed = pressure.observe(self.build)
        with patch.object(maintenance,'active_processes',return_value=[dict(pid=123)]), patch('shared_resources.process_alive',return_value=True):
            result = pressure.recover(self.build)
            self.assertFalse(result['actionable'])
            self.assertEqual(result['reason'],'active-work')
        with patch('shared_resources.process_alive',return_value=False):
            self.assertTrue(pressure.observe(self.build)['actionable'])
            self.assertEqual(pressure.observe(self.build)['requestId'], observed['requestId'])

    def test_pressure_reclaims_a_batch_before_yielding_to_queued_work(self):
        self.free -= 1
        request = pressure.observe(self.build)['requestId']
        (self.build/'runs').mkdir()
        for name in ('first', 'second', 'third', 'protected'):
            path = self.build/'runs'/name
            maintenance.create_run(self.build, path, dict(plannedBytes=0))
            maintenance.seal(self.build, path)
            (path/'.finished').touch()
        maintenance.create_run(self.build, self.build/'runs'/'consumer',
                               dict(plannedBytes=0), inputs=['protected'])
        queue = self.root/'queue'
        queue.mkdir()
        with closing(sqlite3.connect(queue/'dispatch.sqlite3')) as db, db:
            db.execute('CREATE TABLE jobs(id INTEGER, state TEXT, priority INTEGER, pid INTEGER)')
            db.executemany('INSERT INTO jobs VALUES(?,?,?,?)', [
                (1, 'running', 0, os.getppid()), (2, 'pending', 2, 222), (3, 'pending', 1, 333)])
        with patch('shared_resources.DEFAULT_QUEUE', queue), patch('time.time', return_value=10**10), \
             patch.dict(maintenance.POLICY, maximumBatch=2), \
             patch.object(maintenance,'active_processes',return_value=[]), \
             patch.object(maintenance,'tracked_paths',return_value=set()), patch.object(maintenance,'git_state',return_value='fixed'), \
             patch('shared_resources.process_alive',return_value=True):
            result = pressure.recover(self.build)
            self.assertEqual(result['reason'], 'queued-work')
            self.assertFalse(result['actionable'])
            self.assertEqual(result['requestId'], request)
            receipt = json.loads(Path(result['receipt']).read_bytes())
            self.assertEqual(receipt['managed']['queuedJob'], {'id':3,'pid':333})
            self.assertEqual(len(receipt['managed']['batches']), 1)
            self.assertEqual(len(receipt['managed']['items']), 2)
            self.assertEqual(len(list((self.build/'runs').iterdir())), 3)
            self.assertTrue((self.build/'runs'/'protected').is_dir())
        with patch('shared_resources.process_alive',return_value=False):
            self.assertTrue(pressure.observe(self.build)['actionable'])

    def test_registration_failure_does_not_refuse_real_capacity(self):
        self.free -= 1
        with patch.object(pressure,'update_state',side_effect=OSError('read-only pressure registry')):
            result = budget.check(self.build,planned=1)
        self.assertTrue(result['allowed'])
        self.assertEqual(result['pressure']['phase'],'observation-error')

    def test_git_interruption_preserves_reason_and_waits_for_the_successor(self):
        self.free -= 1
        managed = dict(status='deferred-git-state-changed', stopReason='git-state-changed',
                       items=[dict(path='completed', logicalBytes=128, volumeFreedBytes=4096)])
        with patch.object(maintenance,'daily',return_value=dict(status=managed['status'], managed=managed)), \
             patch.object(pressure,'queued_successor',return_value={'id':3,'pid':333}), \
             patch('shared_resources.process_alive',return_value=True):
            result = pressure.recover(self.build)
            self.assertEqual(result['reason'], 'git-state-changed')
            self.assertFalse(result['actionable'])
            receipt = json.loads(Path(result['receipt']).read_bytes())
            self.assertEqual(receipt['managed']['items'], managed['items'])
        with patch('shared_resources.process_alive',return_value=False):
            self.assertTrue(pressure.observe(self.build)['actionable'])

    def test_exhaustion_is_quiet_until_work_changes(self):
        self.free -= 1
        with patch.object(maintenance,'active_processes',return_value=[]):
            result = pressure.recover(self.build)
            self.assertTrue(result['active'])
            self.assertFalse(result['actionable'])
            with patch.object(maintenance,'daily',side_effect=AssertionError('empty retry')):
                self.assertFalse(pressure.recover(self.build)['actionable'])
        # The regular daily plan remains independent.
        with patch.object(maintenance,'active_processes',return_value=[]):
            self.assertEqual(maintenance.daily(self.build,True)['managed']['stopReason'],'drained')
        run = self.build/'runs/new-run'
        run.parent.mkdir(exist_ok=True)
        maintenance.create_run(self.build,run,dict(plannedBytes=128))
        maintenance.seal(self.build,run)
        (run/'.finished').touch()
        with patch('time.time',return_value=10**10):
            self.assertTrue(pressure.observe(self.build)['actionable'])

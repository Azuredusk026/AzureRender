"""Regression checks for concurrent task closeout and runtime protection."""
import engine_paths
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import artifact_activity as activity
import artifact_budget as budget
import artifact_maintenance as maintenance


class ActivityTests(unittest.TestCase):
    def setUp(self):
        tmp = engine_paths.ROOT / 'build' / 'maintenance' / 'tests'
        tmp.mkdir(parents=True, exist_ok=True)
        fixture = tempfile.TemporaryDirectory(dir=tmp)
        self.addCleanup(fixture.cleanup)
        self.root = Path(fixture.name)
        self.build = self.root / 'build'
        (self.build / 'runs').mkdir(parents=True)
        self.home = self.root / 'coord'
        self.launch = self.home / 'FINAL_LAUNCH'
        self.launch.mkdir(parents=True)
        self.queue = self.home / 'resources'
        self.queue.mkdir()
        (self.launch / 'delivery-lock.json').write_text('{}')
        (self.home / 'ACTIVE_RELEASE.json').write_text('{}')
        self.names = [f'20261220-113010-cpu-test-{i:06x}' for i in range(5)]

    def closed(self, name):
        run = self.build / 'runs' / name
        maintenance.create_run(self.build, run, dict(plannedBytes=1024))
        (run / 'objects.obj').write_bytes(b'fixture')
        (run / 'receipt.md').write_text('summary')
        maintenance.seal(self.build, run)
        (run / '.finished').touch()
        return run

    def apply(self, selected, busy):
        return maintenance.maintain(self.build, accepted=selected, apply=True,
                                    tracked=set(), busy=busy, git=lambda: 'same')

    def test_only_busy_target_is_deferred(self):
        a, b, untouched = [self.closed(k) for k in self.names[:3]]
        seen = [dict(pid=20, name='python.exe', runs=[b.name])]
        report = self.apply({a.name, b.name}, seen)
        self.assertEqual(report['occupiedRuns'], [b.name])
        self.assertFalse(a.exists())
        self.assertTrue(b.exists() and untouched.exists())
        self.assertTrue(Path(report['items'][0]['evidence']).is_file())
        self.assertEqual(self.apply({b.name}, seen)['status'], 'deferred-active-work')
        self.assertEqual(self.apply({b.name}, [])['status'], 'completed')

    def test_idle_interpreter_does_not_block_other_runs(self):
        run = self.closed(self.names[0])
        audit = [dict(ProcessId=os.getpid(), Name='python.exe'),
                 dict(ProcessId=118317, Name='python.exe', CommandLine=f'python {self.root}/job.py'),
                 dict(ProcessId=118318, Name='python.exe', CommandLine=f'python run.py --input-run {run.name}')]
        sample = subprocess.CompletedProcess([], 0, json.dumps(audit), '')
        with patch.object(maintenance.subprocess, 'run', return_value=sample):
            busy = maintenance.active_processes(self.root)
        self.assertEqual([p['pid'] for p in activity.occupied(busy, run.name)], [118318])
        self.assertFalse(activity.occupied(busy, self.names[1]))

    def test_operational_sources_and_not_markdown(self):
        one, two, three, four, five = self.names
        (self.launch / 'notes.md').write_text(one)
        (self.launch / 'Room.lnk').write_bytes(two.encode('utf-16le'))
        (self.home / 'ACTIVE_RELEASE.json').write_text(json.dumps([three]))
        (self.launch / 'delivery-lock.json').write_text(json.dumps([four]))
        with closing(sqlite3.connect(self.queue / 'dispatch.sqlite3')) as db, db:
            db.execute('CREATE TABLE jobs(output, state)')
            db.executemany('INSERT INTO jobs VALUES(?,?)', [(five, 'pending'), (one, 'failed')])
        self.assertEqual(activity.runtime_names(self.build, self.home), {two, three, four, five})

    def test_marker_pinned_and_lease_survive(self):
        a, b, pinned = [self.closed(k) for k in [*self.names[:2], '20261220-123000-pinned-aabbcc']]
        (a / '.keep').touch()
        (self.build / 'maintenance').mkdir(parents=True, exist_ok=True)
        (self.build / 'maintenance' / 'pinned-runs.json').write_text(json.dumps(dict(
            schemaVersion=1, pinned={pinned.name: dict(reason='unit test', expiresAt=None)})))
        maintenance.create_run(self.build, self.build / 'runs' / 'consumer', dict(plannedBytes=10), [b.name])
        self.assertEqual(self.apply({a.name, b.name, pinned.name}, [])['items'], [])
        self.assertTrue(a.exists() and b.exists() and pinned.exists())

    def test_nested_launch_links_keep_only_runtime_targets(self):
        nested = self.launch / 'samples' / 'rollback'
        nested.mkdir(parents=True)
        a, b = self.names[:2]
        (nested / 'Route.LNK').write_bytes(a.encode('utf-16le'))
        (nested / 'readme.md').write_text(b)
        self.assertEqual(activity.runtime_names(self.build, self.home), {a})

    def test_pinned_whitelist_and_no_transitive_runtime_lock(self):
        ancestor = self.names[0]
        direct_rt = self.names[1]
        legacy_name = '20261220-113010-thesis-old-abc123'
        pinned_keep = '20261220-113010-pinned-keep-def456'
        pinned_expired = '20261220-113010-pinned-exp-111222'
        runs = {
            ancestor: dict(status='closed'),
            direct_rt: dict(status='closed', inputs=[ancestor]),
            legacy_name: dict(status='closed'),
            pinned_keep: dict(status='closed', inputs=[ancestor]),
            pinned_expired: dict(status='closed'),
        }
        (self.build / 'maintenance').mkdir(parents=True, exist_ok=True)
        (self.build / 'maintenance' / 'pinned-runs.json').write_text(json.dumps(dict(
            schemaVersion=1,
            pinned={
                pinned_keep: dict(reason='keep forever', expiresAt=None),
                pinned_expired: dict(reason='expired', expiresAt='2020-01-01'),
            })))
        with patch.object(activity, 'runtime_names', return_value={direct_rt}):
            protected = activity.protected(self.build, runs)
        self.assertEqual(protected, {direct_rt, pinned_keep})
        self.assertNotIn(ancestor, protected)
        self.assertNotIn(legacy_name, protected)
        self.assertNotIn(pinned_expired, protected)

    def test_reconcile_index_cleans_dead_leases_and_ghost_active(self):
        import time
        alive_consumer = self.build / 'ext-alive'
        alive_consumer.mkdir()
        dead_consumer = self.build / 'ext-dead'
        a = self.closed(self.names[0])
        b = self.closed(self.names[1])
        ghost = self.names[2]
        with maintenance.database(self.build, True) as db:
            maintenance.save(db, 'external-input-alive', dict(
                status='active', reservedBytes=0, inputs=[a.name],
                externalConsumer=str(alive_consumer), owner='t', created=time.time(),
                processPid=None, generation=1, blocked=None))
            maintenance.save(db, 'external-input-dead', dict(
                status='active', reservedBytes=0, inputs=[b.name],
                externalConsumer=str(dead_consumer), owner='t', created=time.time(),
                processPid=None, generation=1, blocked=None))
            maintenance.save(db, ghost, dict(
                status='active', reservedBytes=1024, inputs=[b.name],
                created=time.time(), processPid=None, generation=1, blocked=None))
        preview = maintenance.reconcile_index(self.build, apply=False)
        self.assertEqual(preview['deadExternalLeases'], ['external-input-dead'])
        self.assertEqual(preview['ghostActiveRuns'], [ghost])
        applied = maintenance.reconcile_index(self.build, apply=True)
        self.assertTrue(applied['applied'])
        with maintenance.database(self.build) as db:
            records = maintenance.rows(db)
        self.assertIn('external-input-alive', records)
        self.assertNotIn('external-input-dead', records)
        self.assertEqual(records[ghost]['status'], 'released')
        self.assertEqual(records[ghost]['reservedBytes'], 0)
        self.assertTrue(records[ghost]['reconciledMissing'])
        self.assertIn(a.name, maintenance.protected_names(records, build=self.build))
        self.assertNotIn(b.name, maintenance.protected_names(records, build=self.build))

    def test_stale_active_drift_blocked_keep_ttl_and_historical_cleanup(self):
        import time
        old = time.time() - 20 * 86400
        stale = self.build / 'runs' / self.names[0]
        maintenance.create_run(self.build, stale, dict(plannedBytes=1024))
        (stale / 'scratch.bin').write_bytes(b'x' * 10)
        for child in stale.iterdir():
            os.utime(child, (old, old))
        os.utime(stale, (old, old))
        with maintenance.database(self.build, True) as db:
            rec = maintenance.rows(db)[stale.name]
            rec['created'] = old
            maintenance.save(db, stale.name, rec)

        drift = self.closed(self.names[1])
        (drift / 'objects.obj').write_bytes(b'mutated')
        os.utime(drift, (old, old))
        with maintenance.database(self.build, True) as db:
            rec = maintenance.rows(db)[drift.name]
            rec.update(retainRecovery=False, closed=old,
                       blocked='Task changed after recovery verification')
            maintenance.save(db, drift.name, rec)

        old_keep = self.closed(self.names[2])
        keep_file = old_keep / '.keep'
        keep_file.touch()
        os.utime(keep_file, (old, old))
        os.utime(old_keep / '.finished', (old, old))
        os.utime(old_keep, (old, old))
        with maintenance.database(self.build, True) as db:
            rec = maintenance.rows(db)[old_keep.name]
            rec['closed'] = old
            maintenance.save(db, old_keep.name, rec)

        hist = self.build / 'runs' / '20261101-010101-legacy-abc123'
        hist.mkdir()
        (hist / 'old.bin').write_bytes(b'old')
        os.utime(hist / 'old.bin', (old, old))
        os.utime(hist, (old, old))

        report = maintenance.maintain(self.build, apply=True, busy=[], tracked=set(), git=lambda: 'same')
        self.assertEqual(report['status'], 'completed')
        self.assertFalse(stale.exists())
        self.assertFalse(drift.exists())
        self.assertFalse(old_keep.exists())

        hres = maintenance.clean_historical_runs(self.build, True, [], tracked=set())
        self.assertEqual(hres['status'], 'completed')
        self.assertFalse(hist.exists())

    def test_retained_and_recent_input_survive_old_root(self):
        import time
        old = time.time() - 20 * 86400
        recent, retained, queued = [self.build / 'runs' / n for n in self.names[:3]]
        for path in (recent, retained, queued):
            maintenance.create_run(self.build, path, dict(plannedBytes=1024), retain_recovery=path == retained)
            os.utime(path / 'budget.json', (old, old))
            os.utime(path, (old, old))
            with maintenance.database(self.build, True) as db:
                rec = maintenance.rows(db)[path.name]
                rec['created'] = old
                maintenance.save(db, path.name, rec)
        (recent / 'budget.json').touch()
        with closing(sqlite3.connect(self.queue / 'dispatch.sqlite3')) as db, db:
            db.execute('CREATE TABLE jobs(output, state)')
            db.execute('INSERT INTO jobs VALUES(?,?)', (self.names[3], 'pending'))
        with patch.object(activity, 'coordination', return_value=self.home):
            records = {self.names[3]: dict(inputs=[queued.name])}
            self.assertIn(queued.name, activity.protected(self.build, records))
        maintenance.maintain(self.build, apply=True, busy=[], tracked=set(), git=lambda: 'same')
        self.assertTrue(recent.exists() and retained.exists())
        activity.pinned_path(self.build).write_text('[]')
        with self.assertRaises(ValueError):
            activity.pinned_names(self.build)

    def test_live_lease_requires_dispatch_record(self):
        run = self.build / 'runs' / self.names[1]
        with patch.object(activity, 'coordination', return_value=self.home):
            (self.queue / 'current.json').write_text(json.dumps(dict(
                output=str(run), pid=os.getpid(), state='held')))
            with closing(sqlite3.connect(self.queue / 'dispatch.sqlite3')) as db, db:
                db.execute('CREATE TABLE jobs(output, state, pid)')
                with self.assertRaises(ValueError):
                    activity.require_dispatch(self.build, run, ['ctest.exe'])
                with self.assertRaises(ValueError):
                    activity.require_dispatch(self.build, run, ['python', 'whole3.py'])
                db.execute('INSERT INTO jobs VALUES(?,?,?)', (str(run), 'running', os.getpid()))
            self.assertEqual(activity.require_dispatch(self.build, run, ['ctest.exe']), 1)

    def interrupted_run(self):
        path = self.build / 'runs' / self.names[0]
        maintenance.create_run(self.build, path, dict(plannedBytes=1024*1024))
        (path / 'budget.json').write_text('{}')
        with maintenance.database(self.build, True) as db:
            row = maintenance.rows(db)[path.name]
            row.update(dispatchJob=71, dispatchPid=122, processPid=123, generation=5)
            maintenance.save(db, path.name, row)
        (self.queue / 'current.json').write_text(json.dumps(dict(
            output=str(path), pid=os.getpid(), state='held')))
        with closing(sqlite3.connect(self.queue / 'dispatch.sqlite3')) as db, db:
            db.execute('CREATE TABLE jobs(id INTEGER PRIMARY KEY, output, state, pid, started, reason)')
            db.executemany('INSERT INTO jobs VALUES(?,?,?,?,?,?)', [
                (71, str(path), 'interrupted', 122, 1, 'Queue process exited'),
                (72, str(path), 'running', os.getpid(), 2, None)])
        return path, row

    @unittest.skipUnless(os.name == 'nt', 'Windows job objects')
    def test_recover_only_exact_interrupted_job(self):
        path, old = self.interrupted_run()
        with patch.object(budget.shutil, "disk_usage", return_value=(500*2**30, 100*2**30, 400*2**30)), \
             patch.object(activity, 'coordination', return_value=self.home), patch(
                'shared_resources.process_alive', return_value=False):
            result = maintenance.guarded_run(self.build, path.name, [sys.executable,'-c','print(72)'], 8)
        self.assertEqual(result['exitCode'], 0)
        self.assertEqual(result['previousInterrupted']['dispatchJob'], 71)
        with maintenance.database(self.build) as db:
            row = maintenance.rows(db)[path.name]
        self.assertEqual(row['generation'], old['generation'] + 1)
        self.assertEqual(row['lastInterrupted']['resumedBy'], 72)
        self.assertIsNone(row['processPid'])
        self.assertNotIn('dispatchJob', row)
        self.assertNotIn('dispatchPid', row)

    def test_keep_unconfirmed_or_live_job(self):
        path, old = self.interrupted_run()
        with patch.object(activity, 'coordination', return_value=self.home), patch(
                'shared_resources.process_alive') as alive:
            for pid in (122,123):
                alive.side_effect = lambda check: check == pid
                with self.assertRaisesRegex(ValueError, 'idle'):
                    maintenance.guarded_run(self.build, path.name, [sys.executable, '-c', 'pass'], 5)
            alive.side_effect = None
            alive.return_value = False
            for ticket, target, changes in [(None,path,{}), (71,path,{}), (72,path.parent,{}),
                    (72,path,{'dispatchJob':70}), (72,path,{'dispatchPid':99}), (72,path,{'processPid':-1})]:
                self.assertFalse(activity.interrupted_owner(self.build,target,old | changes,ticket))
            with closing(sqlite3.connect(self.queue / 'dispatch.sqlite3')) as db, db:
                db.execute("UPDATE jobs SET state='failed' WHERE id=71")
            self.assertFalse(activity.interrupted_owner(self.build,path,old,72))
        with maintenance.database(self.build) as db:
            self.assertEqual(maintenance.rows(db)[path.name], old)

    def test_room_cap_under_index_lock(self):
        with patch.object(activity, 'coordination', return_value=self.home):
            for i in range(12):
                maintenance.create_run(self.build, self.build / 'runs' / f'test-room-tier-{i}', dict(plannedBytes=10))
            with self.assertRaisesRegex(ValueError, 'limit'):
                maintenance.create_run(self.build, self.build / 'runs' / 'test-room-tier-12', dict(plannedBytes=10))

    def test_shared_pressure_request_boundaries(self):
        import artifact_pressure as pressure
        with patch.object(activity, 'coordination', return_value=self.home):
            def query(available):
                return pressure.observe(self.build, refresh=False, sampled_free=available)

            self.assertFalse(query(pressure.LOW)['active'])
            self.assertTrue(query(pressure.LOW - 1)['active'])
            self.assertTrue(query(pressure.HIGH)['active'])
            self.assertFalse(query(pressure.HIGH + 1)['active'])

    def test_shared_floor_allows_exact_boundary(self):
        gib = 2**30
        with patch.object(activity, 'coordination', return_value=self.home), patch.object(
                budget.shutil, 'disk_usage', return_value=(500*gib, 419*gib, 81*gib)):
            self.assertTrue(budget.check(self.build, planned=gib)['allowed'])
            result = budget.check(self.build, planned=gib+1)
            self.assertFalse(result['allowed'])
            self.assertEqual(result['reserveBytes'], 80*gib)

    def test_sealed_intermediate_keeps_its_inputs(self):
        a, b, c = self.names[:3]
        self.closed(a)
        root = self.build / 'runs'
        maintenance.create_run(self.build, root/b, dict(plannedBytes=1024), [a])
        maintenance.finish_task(self.build, root/b)
        maintenance.create_run(self.build, root/c, dict(plannedBytes=1024), [b])
        with self.assertRaisesRegex(ValueError, 'active input'):
            maintenance.finish_task(self.build, root/a, release=True)
        self.assertFalse(self.apply({a, b}, [])['items'])

    def test_releasing_drift_does_not_replace_seal(self):
        run = self.closed(self.names[0])
        (run / 'objects.obj').write_bytes(b'edited')
        with patch.object(maintenance, 'tracked_paths', return_value=set()), patch.object(
                maintenance, 'git_state', return_value='same'), patch.object(
                maintenance, 'active_processes', return_value=[]):
            result = maintenance.finish_task(self.build, run, release=True)
        self.assertEqual(result['status'], 'blocked')
        self.assertTrue(run.exists())

    def test_native_capture_reclaims_unless_pinned(self):
        path = self.build / 'runs' / self.names[0]
        pinned = self.build / 'runs' / self.names[1]
        for target in (path, pinned):
            maintenance.create_run(self.build, target, dict(plannedBytes=1024))
            (target / 'capture.rdc').write_bytes(b'fixture')
            maintenance.finish_task(self.build, target)
        (self.build / 'maintenance').mkdir(parents=True, exist_ok=True)
        (self.build / 'maintenance' / 'pinned-runs.json').write_text(json.dumps(dict(
            schemaVersion=1, pinned={pinned.name: dict(reason='keep capture', expiresAt=None)})))
        result = self.apply({path.name, pinned.name}, [])
        self.assertEqual(result['status'], 'completed')
        self.assertFalse(path.exists())
        self.assertTrue(pinned.exists())

"""Exercise recovery bytes and destructive boundaries in isolated fixtures."""
import json
import os
from pathlib import Path
from itertools import chain, repeat
import tempfile
import time
import unittest
import sys
import subprocess
import sqlite3
from contextlib import contextmanager
from unittest.mock import patch

import artifact_maintenance as maintenance


class MaintenanceTests(unittest.TestCase):
    def test_sdk_caches_inherit_the_managed_task_and_leave_parent_unchanged(self):
        path=self.create(recovery=False)
        keys=['DOTNET_CLI_HOME','NUGET_PACKAGES','NUGET_HTTP_CACHE_PATH',
              'NUGET_PLUGINS_CACHE_PATH','NUGET_SCRATCH','DOTNET_BUNDLE_EXTRACT_BASE_DIR']
        command=[sys.executable,'-c','import os,json; print(json.dumps({k:os.environ.get(k) for k in '+repr(keys)+'}))']
        with patch.object(os,'environ',dict(os.environ) | dict.fromkeys(keys,'C:/inherited-cache')):
            result=maintenance.guarded_run(self.build,path.name,command,timeout=5)
            self.assertTrue(all(os.environ[key]=='C:/inherited-cache' for key in keys))
        self.assertEqual(result['exitCode'],0)
        actual=json.loads((path/'process.log').read_text())
        for key in keys:
            self.assertTrue(Path(actual[key]).is_relative_to(path/'tmp'),key)
        environment=maintenance.managed_environment(path/'tmp',{'PATH':'preserved'})
        self.assertEqual(environment['PATH'],'preserved')
        self.assertEqual(environment['DOTNET_GENERATE_ASPNET_CERTIFICATE'],'false')
        self.assertEqual(environment['DOTNET_ADD_GLOBAL_TOOLS_TO_PATH'],'false')

    def test_measure_bounds_filesystem_queries_for_nested_payload(self):
        path=self.build/'runs'/'bounded-scan';path.mkdir()
        for directory in range(10):
            folder=path/str(directory);folder.mkdir()
            for index in range(10):(folder/str(index)).write_bytes(b'abc')
        with patch.object(os,'stat',wraps=os.stat) as observations:
            measured=maintenance.measure(path)
        self.assertEqual(measured,300)
        self.assertLessEqual(observations.call_count,500,'Per-file ancestor queries consume the foreground monitoring budget')

    def test_measure_tolerates_a_file_removed_after_directory_enumeration(self):
        path=self.create(recovery=False);temporary=path/'tmp';temporary.mkdir();fleeting=temporary/'linker.tmp';fleeting.write_bytes(b'transient')
        scandir=os.scandir
        @contextmanager
        def observed(folder):
            with scandir(folder) as entries:
                captured=list(entries)
                if Path(folder)==temporary and fleeting.exists():fleeting.unlink()
                yield iter(captured)
        with patch.object(os,'scandir',side_effect=observed):
            measured=maintenance.measure(path)
        self.assertFalse(fleeting.exists());self.assertGreaterEqual(measured,len(b'generated output'))

    def test_measure_rejects_a_missing_task_root(self):
        with self.assertRaises(FileNotFoundError):maintenance.measure(self.build/'runs'/'absent')

    def test_measure_retries_when_windows_removes_a_busy_temporary_directory(self):
        root = self.build / 'runs' / 'deleting-directory'
        busy = root / 'busy'
        busy.mkdir(parents=True)
        (root / 'retained.bin').write_bytes(b'retained')
        scan = os.scandir

        def enumerate_directory(directory):
            if Path(directory) == busy:
                busy.rmdir()
                error = PermissionError('Windows directory is being removed')
                error.winerror = 5
                raise error
            return scan(directory)

        with patch.object(os, 'scandir', side_effect=enumerate_directory):
            self.assertEqual(maintenance.measure(root), 8)

    def test_measure_rejects_nested_git_and_unreadable_directories(self):
        path=self.build/'runs'/'protected-scan';path.mkdir();(path/'.git').mkdir()
        with self.assertRaises(ValueError):maintenance.measure(path)
        with patch.object(os,'scandir',side_effect=PermissionError('Unreadable task')):
            with self.assertRaises(PermissionError):maintenance.measure(path)

        error = PermissionError('Windows directory remains unreadable')
        error.winerror = 5
        with patch.object(os, 'scandir', side_effect=error):
            with self.assertRaises(PermissionError):
                maintenance.measure(path)

    def test_measure_rejects_directory_junctions(self):
        path=self.create(recovery=False);outside=self.root/'measure-outside';outside.mkdir()
        try:(path/'linked').symlink_to(outside,target_is_directory=True)
        except OSError:
            import _winapi
            _winapi.CreateJunction(str(outside),str(path/'linked'))
        with self.assertRaises(ValueError):maintenance.measure(path)
        self.assertTrue(outside.exists())

    def test_measure_rejects_an_ancestor_replaced_during_enumeration(self):
        path=self.build/'runs'/'replaced-ancestor';path.mkdir()
        branch=path/'branch';(branch/'nested').mkdir(parents=True)
        outside=self.root/'foreign-tree';(outside/'nested').mkdir(parents=True)
        (outside/'nested'/'payload').write_bytes(b'foreign')
        scandir=os.scandir
        @contextmanager
        def observed(folder):
            with scandir(folder) as entries:captured=list(entries)
            if Path(folder)==branch:
                branch.rename(path/'retired-branch')
                try:branch.symlink_to(outside,target_is_directory=True)
                except OSError:
                    import _winapi
                    _winapi.CreateJunction(str(outside),str(branch))
            yield iter(captured)
        with patch.object(os,'scandir',side_effect=observed):
            with self.assertRaises(ValueError):maintenance.measure(path)
        self.assertEqual((outside/'nested'/'payload').read_bytes(),b'foreign')

    def test_foreground_temporary_files_are_inside_the_task_budget(self):
        path=self.create(recovery=False)
        outside=self.root/'inherited-temp';outside.mkdir()
        keys=['TEMP','TMP','TMPDIR','SQLITE_TMPDIR']
        command=[sys.executable,'-c',
                 'import tempfile,pathlib,json,os; '
                 'p=pathlib.Path(tempfile.mkdtemp())/"payload.bin"; '
                 'p.write_bytes(b"temporary-payload"); '
                 'print(json.dumps(dict(path=str(p),environment={k:os.environ.get(k) for k in ["TEMP","TMP","TMPDIR","SQLITE_TMPDIR"]})))']
        with patch.object(os,'environ',dict(os.environ) | dict.fromkeys(keys,str(outside))):
            result=maintenance.guarded_run(self.build,path.name,command,timeout=5)
            self.assertTrue(all(os.environ[key]==str(outside) for key in keys))
        self.assertEqual(result['exitCode'],0)
        actual=json.loads((path/'process.log').read_text())
        temporary=path/'tmp'
        self.assertTrue(Path(actual['path']).is_relative_to(temporary))
        self.assertEqual(set(actual['environment'].values()),{str(temporary.resolve())})
        self.assertEqual(Path(actual['path']).read_bytes(),b'temporary-payload')
        self.assertGreaterEqual(maintenance.measure(path),len(b'temporary-payload'))
        self.assertEqual(list(outside.iterdir()),[])

    def test_invalid_temporary_directory_prevents_launch_and_releases_process_claim(self):
        path=self.create(recovery=False);(path/'tmp').write_bytes(b'file')
        with patch.object(maintenance.subprocess,'Popen') as launch:
            with self.assertRaises(OSError):
                maintenance.guarded_run(self.build,path.name,[sys.executable,'-c','pass'],timeout=5)
        launch.assert_not_called()
        with maintenance.database(self.build) as db:
            self.assertIsNone(maintenance.rows(db)[path.name]['processPid'])

    def test_git_tracking_protection_uses_index_paths_with_one_root_resolution(self):
        subprocess.run(['git','init','--quiet',str(self.root)],check=True,capture_output=True)
        folder=self.root/'sources';folder.mkdir()
        expected=set()
        for i in range(100):
            path=folder/(str(i)+'.bin');path.write_bytes(b'source');expected.add(path.absolute())
        subprocess.run(['git','-C',str(self.root),'add','sources'],check=True,capture_output=True)
        resolve=Path.resolve;resolved=[]
        def observed(path,*args,**kwargs):resolved.append(path);return resolve(path,*args,**kwargs)
        with patch.object(Path,'resolve',observed):actual=maintenance.tracked_paths(self.root)
        self.assertEqual(actual,expected);self.assertLessEqual(len(resolved),1)

    def test_indexed_symbolic_link_protects_name_and_referent(self):
        subprocess.run(['git','init','--quiet',str(self.root)],check=True,capture_output=True)
        source=self.root/'source.glb';source.write_bytes(b'canonical')
        link=self.root/'indexed.glb'
        try:link.symlink_to(source.name)
        except OSError:self.skipTest('Symbolic link creation is unavailable')
        subprocess.run(['git','-C',str(self.root),'-c','core.symlinks=true','add','indexed.glb'],check=True,capture_output=True)
        actual=maintenance.tracked_paths(self.root)
        self.assertIn(link.absolute(),actual);self.assertIn(source.absolute(),actual)

    def test_indexed_gitlink_protects_its_entire_directory(self):
        subprocess.run(['git','init','--quiet',str(self.root)],check=True,capture_output=True)
        module=self.root/'nested module';module.mkdir();(module/'output.bin').write_bytes(b'fixture')
        entry='160000,'+'1'*40+',nested module'
        subprocess.run(['git','-C',str(self.root),'update-index','--add','--cacheinfo',entry],check=True,capture_output=True)
        tracked=maintenance.tracked_paths(self.root)
        self.assertIn(module.absolute(),tracked)
        self.assertTrue(tracked.protects(module/'output.bin'))
        self.assertTrue(tracked.protects(self.root))
        self.assertFalse(tracked.protects(self.root/'nested module-copy'/'output.bin'))

    def test_daily_asset_copy_policy_removes_only_verified_model(self):
        subprocess.run(['git','init','--quiet',str(self.root)],check=True,capture_output=True)
        from test_artifact_asset_cleanup import AssetCopiesTests
        subprocess.run(['git', 'init', '--quiet', str(self.root)], check=True, capture_output=True)
        _,source,target,catalog,lock=AssetCopiesTests().fixture(self.root)
        maintenance.write_json(self.build/'maintenance/asset-copy-cleanup-policy.json',dict(catalog=str(catalog),lock=str(lock),maximumBytes=source.stat().st_size,maximumFiles=1))
        with patch.object(maintenance,'active_processes',return_value=[]),patch('artifact_asset_cleanup.active_processes',return_value=[]):
            result=maintenance.daily(self.build,apply=True)
        self.assertFalse(target.exists());self.assertTrue(source.exists());self.assertEqual(result['assetCopies']['files'],1)

    def test_daily_active_work_defers_model_cleanup_without_index(self):
        from test_artifact_asset_cleanup import AssetCopiesTests
        _,source,target,catalog,lock=AssetCopiesTests().fixture(self.root)
        maintenance.write_json(self.build/'maintenance/asset-copy-cleanup-policy.json',dict(catalog=str(catalog),lock=str(lock)))
        with patch.object(maintenance,'active_processes',return_value=['active-player']):result=maintenance.daily(self.build,apply=True)
        self.assertTrue(target.exists());self.assertEqual(result['managed']['status'],'deferred-active-work');self.assertIsNone(result['assetCopies'])

    def expired_generated_tasks(self,count):
        result=[];when=time.time()-2*86400
        for index in range(count):
            path=self.create('daily-'+str(index),recovery=False);self.close(path)
            with maintenance.database(self.build,True) as db:
                record=maintenance.rows(db)[path.name];record['closed']=when;maintenance.save(db,path.name,record)
            os.utime(path/'.finished',(when,when));result.append(path)
        return result

    def daily_fixture(self,**patches):
        from contextlib import ExitStack
        stack=ExitStack()
        stack.enter_context(patch.object(maintenance,'active_processes',return_value=[]))
        stack.enter_context(patch.object(maintenance,'tracked_paths',return_value=set()))
        stack.enter_context(patch.object(maintenance,'git_state',return_value='same'))
        stack.enter_context(patch('artifact_pipeline_cache.clean',return_value={'status':'idle'}))
        stack.enter_context(patch.dict(maintenance.POLICY,maximumBatch=2,**patches))
        return stack

    def test_daily_drains_multiple_batches_of_expired_generated_tasks(self):
        paths=self.expired_generated_tasks(5)
        with self.daily_fixture():result=maintenance.daily(self.build,apply=True)
        self.assertTrue(all(not path.exists() for path in paths))
        self.assertEqual(len(result['managed']['items']),5)
        self.assertEqual([len(batch['items']) for batch in result['managed']['batches']],[2,2,1])
        self.assertEqual(result['managed']['stopReason'],'drained')

    def test_daily_continues_past_ten_batches(self):
        paths = self.expired_generated_tasks(11)
        with self.daily_fixture(), patch.dict(maintenance.POLICY, maximumBatch=1):
            result = maintenance.daily(self.build, apply=True)
        self.assertEqual(len(result['managed']['batches']), 11)
        self.assertEqual(result['managed']['stopReason'], 'drained')
        self.assertTrue(all(not path.exists() for path in paths))

    def test_daily_does_not_rescan_a_blocked_active_tree_in_the_same_drain(self):
        locked = self.create('nested-checkout', recovery=False)
        (locked / 'nested' / '.git').mkdir()
        stale = time.time() - 8 * 86400
        os.utime(locked, (stale, stale))
        with maintenance.database(self.build, True) as db:
            row = maintenance.rows(db)[locked.name]
            row['created'] = stale
            maintenance.save(db, locked.name, row)
        releasable = self.expired_generated_tasks(2)
        with self.daily_fixture(), patch.dict(maintenance.POLICY, maximumBatch=1), patch.object(
                maintenance, 'active_processes', side_effect=[[], [], [], [], ['stop-retry']]):
            result = maintenance.daily(self.build, apply=True)['managed']
        self.assertEqual(result['stopReason'], 'drained')
        self.assertEqual(sum('blocked' in item for item in result['items']), 1)
        self.assertTrue((locked / 'nested' / '.git').is_dir())
        self.assertTrue(all(not path.exists() for path in releasable))
        self.assertIn(str(locked), maintenance.maintain(self.build)['candidates'])

    def test_daily_rechecks_activity_between_batches(self):
        paths=self.expired_generated_tasks(5)
        with self.daily_fixture(),patch.object(maintenance,'active_processes',side_effect=[[],['active-player']]):
            result=maintenance.daily(self.build,apply=True)
        self.assertEqual(sum(path.exists() for path in paths),3)
        self.assertEqual(result['managed']['status'],'deferred-active-work')
        self.assertEqual(result['managed']['stopReason'],'active-work')
        self.assertIsNone(result['pipelineCaches'])

    def test_drain_continues_after_elapsed_minutes(self):
        paths=self.expired_generated_tasks(5);clock=[0.0];original=maintenance.maintain
        def first_batch(*args,**kwargs):
            result=original(*args,**kwargs);clock[0]+=121;return result
        with self.daily_fixture(),patch.object(maintenance.time,'monotonic',side_effect=lambda:clock[0]),patch.object(maintenance,'maintain',side_effect=first_batch):
            result=maintenance.daily(self.build,apply=True)
        self.assertTrue(all(not p.exists() for p in paths))
        self.assertEqual(result['managed']['stopReason'],'drained')

    def test_daily_protects_blocked_run_and_continues_with_other_runs(self):
        paths=self.expired_generated_tasks(5);(paths[0]/'nested/payload.bin').write_bytes(b'changed after sealing')
        with self.daily_fixture():result=maintenance.daily(self.build,apply=True)
        self.assertEqual(result['status'],'completed-with-blocked-items')
        self.assertTrue(paths[0].exists())
        self.assertTrue(all(not path.exists() for path in paths[1:]))
        self.assertEqual(result['managed']['stopReason'],'drained')
        self.assertEqual(result['pipelineCaches'],{'status':'idle'})

    def test_explicit_release_revalidates_only_untouched_targets(self):
        subprocess.run(['git', 'init', '--quiet', str(self.root)], check=True)
        original = maintenance.inventory
        for name, tracked in [('unrelated', False), ('tracked', True)]:
            with self.subTest(name=name):
                path = self.create(name, recovery=False)
                self.close(path)
                payload = path/'nested/payload.bin'

                def stage_during_verification(target):
                    result = original(target)
                    item = payload if tracked else self.root/'other.txt'
                    if not tracked:
                        item.write_text('other work', encoding='utf8')
                    subprocess.run(['git', '-C', str(self.root), 'add', '-f', '--',
                                    str(item.relative_to(self.root))], check=True, capture_output=True)
                    return result

                with patch.object(maintenance, 'inventory', side_effect=stage_during_verification):
                    report = maintenance.maintain(self.build, accepted={name}, apply=True, busy=[])
                if tracked:
                    self.assertEqual(report['status'], 'deferred-git-state-changed')
                    self.assertEqual(payload.read_bytes(), b'generated output')
                    self.assertFalse(report['items'])
                else:
                    self.assertEqual(report['status'], 'completed')
                    self.assertEqual(len(report['indexRechecks']), 1)
                    self.assertFalse(path.exists())
                    self.assertEqual((self.root/'other.txt').read_bytes(), b'other work')

    def test_index_digest_includes_worktree_paths_outside_engine(self):
        subprocess.run(['git', 'init', '--quiet', str(self.root)], check=True)
        before = maintenance.git_state(self.build)
        (self.root/'outside').write_bytes(b'file')
        subprocess.run(['git', '-C', str(self.root), 'add', 'outside'], check=True, capture_output=True)
        self.assertNotEqual(before, maintenance.git_state(self.build))

    def test_git_change_keeps_committed_receipt_and_retry_counts_only_remaining_runs(self):
        first, second, protected = self.expired_generated_tasks(3)
        sealed_bytes = maintenance.inventory(first)['bytes']
        consumer = self.build/'runs'/'consumer'
        maintenance.create_run(self.build, consumer, dict(plannedBytes=0), inputs=[protected.name])
        progress = []

        def git_state(_):
            if first.exists():
                return 'stable'
            with maintenance.database(self.build) as db:
                progress.append(json.loads(db.execute('SELECT data FROM maintenance_receipts').fetchone()[0]))
            return 'changed'

        with self.daily_fixture(), patch.object(maintenance, 'git_state', side_effect=git_state):
            interrupted = maintenance.daily(self.build, apply=True)

        result = interrupted['managed']
        self.assertEqual(result['stopReason'], 'git-state-changed')
        self.assertIsNone(interrupted['pipelineCaches'])
        completed, = result['items']
        self.assertEqual(completed['path'], str(first))
        self.assertEqual(completed['logicalBytes'], sealed_bytes)
        self.assertIsInstance(completed['volumeFreedBytes'], int)
        self.assertEqual(progress[0]['status'], 'running')
        self.assertEqual(progress[0]['items'], [completed])
        batch, = result['batches']
        with maintenance.database(self.build) as db:
            durable, = db.execute('SELECT data FROM maintenance_receipts WHERE id=?',
                                  (batch['batchId'],)).fetchone()
            records = maintenance.rows(db)
        self.assertEqual(json.loads(durable)['items'], [completed])
        self.assertEqual(json.loads(durable)['stopReason'], 'git-state-changed')
        self.assertFalse(first.exists())
        self.assertTrue(second.exists())
        self.assertIsNone(records[second.name]['blocked'])

        with self.daily_fixture():
            resumed = maintenance.daily(self.build, apply=True)
        self.assertEqual([item['path'] for item in resumed['managed']['items']], [str(second)])
        with maintenance.database(self.build) as db:
            stored = [json.loads(row[0]) for row in db.execute('SELECT data FROM maintenance_receipts')]
        self.assertCountEqual([item['path'] for receipt in stored for item in receipt['items']],
                              [str(first), str(second)])
        self.assertTrue(protected.exists())

    def test_legacy_git_interruption_rechecks_only_unprotected_verified_runs(self):
        eligible, leased, rejected = self.expired_generated_tasks(3)
        maintenance.create_run(self.build, self.build/'runs'/'consumer', dict(plannedBytes=0), inputs=[leased.name])
        with maintenance.database(self.build, True) as db:
            records = maintenance.rows(db)
            for path in (eligible, leased, rejected):
                records[path.name]['blocked'] = ('Git state changed during maintenance' if path != rejected
                                                  else 'Compact evidence ownership/digest differs')
                maintenance.save(db, path.name, records[path.name])
        with self.daily_fixture():
            result = maintenance.daily(self.build, apply=True)
        self.assertEqual([item['path'] for item in result['managed']['items']], [str(eligible)])
        self.assertTrue(leased.is_dir())
        self.assertTrue(rejected.is_dir())
        with maintenance.database(self.build) as db:
            self.assertIsNone(maintenance.rows(db)[eligible.name]['blocked'])

    def test_shared_deadline_protects_expired_compact_evidence(self):
        path=self.create(recovery=False);self.close(path);released=self.apply()['items'][0];evidence=Path(released['evidence'])
        result=maintenance.maintain(self.build,apply=True,now=time.time()+40*86400,busy=[],tracked=set(),git=lambda:'same',deadline=time.monotonic()-1)
        self.assertTrue(evidence.exists());self.assertEqual(result['items'],[])

    def test_maintenance_handles_the_largest_expired_task_first(self):
        small = self.create('small', payload=b'small', recovery=False)
        large = self.create('large', payload=b'large' * 1024, recovery=False)
        current = self.create('current', payload=b'current' * 2048, recovery=False)
        for path in (small, large, current):
            self.close(path)
        (current / '.keep').touch()
        with patch.dict(maintenance.POLICY, maximumBatch=1):
            result = self.apply()
        self.assertEqual([item['path'] for item in result['items']], [str(large)])
        self.assertTrue(small.exists())
        self.assertTrue(current.exists())
        self.assertFalse(large.exists())

    def test_maintenance_leaves_a_task_ready_when_verification_consumes_the_deadline(self):
        path = self.create(recovery=False)
        self.close(path)
        clock = [0]
        inventory = maintenance.inventory

        def slow_inventory(target):
            result = inventory(target)
            clock[0] = 5
            return result

        with patch.object(maintenance.time, 'monotonic', side_effect=lambda: clock[0]), patch.object(maintenance, 'inventory', side_effect=slow_inventory):
            result = self.apply(deadline=4)
        self.assertEqual(result['items'], [])
        self.assertTrue(path.is_dir())
        with maintenance.database(self.build) as db:
            record = maintenance.rows(db)[path.name]
        self.assertEqual(record['status'], 'closed')
        self.assertIsNone(record['blocked'])

    def setUp(self):
        fixtures = Path(__file__).resolve().parents[1]/"build/maintenance/tests"
        fixtures.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=fixtures)
        self.root = Path(self.temp.name)
        self.build = self.root/'build'
        (self.build/'runs').mkdir(parents=True)
        self.cold = self.root/'cold'
        # The lifecycle tests control admission independently of the developer's disk.
        disk_usage = type(maintenance.shutil.disk_usage(self.build))
        available = disk_usage(1000 * maintenance.GIB, 500 * maintenance.GIB, 500 * maintenance.GIB)
        disk = patch.object(maintenance.shutil, 'disk_usage', return_value=available)
        disk.start()
        self.addCleanup(disk.stop)

    def tearDown(self):
        self.temp.cleanup()

    def create(self, name='example', payload=b'generated output',recovery=True):
        path = self.build/'runs'/name
        maintenance.create_run(self.build,path,dict(plannedBytes=64*2**20),retain_recovery=recovery)
        (path/'nested').mkdir()
        (path/'nested'/'payload.bin').write_bytes(payload)
        return path

    def close(self, path):
        maintenance.seal(self.build,path)
        (path/'.finished').touch()

    def apply(self, **kwargs):
        return maintenance.maintain(self.build,apply=True,cold=self.cold,
                                    now=time.time()+8*86400,busy=[],tracked=set(),git=lambda:'same',**kwargs)

    def test_monitor_within_reservation_can_sample_during_a_reclamation_transaction(self):
        from artifact_budget import check
        path = self.create(recovery=False)
        with maintenance.database(self.build, True) as writer:
            writer.execute('BEGIN IMMEDIATE')
            result = check(self.build, run=path, planned=0)
            self.assertTrue(result['allowed'])
            self.assertEqual(result['managedPool']['reservedBytes'], 64*2**20)

    def test_monitor_retries_transient_sqlite_contention_while_child_runs(self):
        path = self.create(recovery=False)
        contention = sqlite3.OperationalError('database is locked')
        contention.sqlite_errorcode = sqlite3.SQLITE_BUSY
        with patch('artifact_budget.check', side_effect=chain([contention], repeat({'allowed': True}))):
            result = maintenance.guarded_run(self.build, path.name,
                [sys.executable, '-B', '-c', 'import time; time.sleep(1.4)'], timeout=10)
        self.assertEqual((result['status'], result['exitCode']), ('exited', 0))

    def test_status_has_no_recursive_scan_or_database_creation(self):
        path=self.build/'runs'/'legacy';path.mkdir();(path/'.keep').touch()
        with patch.object(maintenance,'inventory',side_effect=AssertionError('No tree scan')):
            result=maintenance.status(self.build)
        self.assertEqual(result['historicalTasks'],1)
        self.assertFalse(result['recursiveScan'])
        self.assertFalse((self.build/'maintenance').exists())

    def test_status_skips_directory_removed_after_runs_enumeration(self):
        disappearing=self.build/'runs'/'disappearing';disappearing.mkdir();(disappearing/'.keep').touch()
        survivor=self.build/'runs'/'survivor';survivor.mkdir();(survivor/'.keep').touch()
        original_is_link=maintenance.is_link
        removed=False
        def race_is_link(path):
            nonlocal removed
            if path==disappearing and not removed:
                removed=True
                (disappearing/'.keep').unlink()
                disappearing.rmdir()
            return original_is_link(path)
        with patch.object(maintenance,'is_link',side_effect=race_is_link):
            result=maintenance.status(self.build)
        self.assertTrue(removed)
        self.assertEqual(result['rootKeepMarkers'],1)
        self.assertTrue(survivor.exists())

    def test_status_keeps_historical_count_for_linked_directory(self):
        linked=self.build/'runs'/'linked';linked.mkdir();(linked/'.keep').touch()
        original_is_link=maintenance.is_link
        def is_link(path):
            return True if path==linked else original_is_link(path)
        with patch.object(maintenance,'is_link',side_effect=is_link):
            result=maintenance.status(self.build)
        self.assertEqual(result['historicalTasks'],1)
        self.assertEqual(result['rootKeepMarkers'],0)


    def test_status_preserves_real_lstat_errors(self):
        path=self.build/'runs'/'permission-error';path.mkdir();(path/'.keep').touch()
        with patch.object(Path,'is_symlink',side_effect=PermissionError('access denied')):
            with self.assertRaises(PermissionError):
                maintenance.status(self.build)

    def test_large_existing_reservations_do_not_block_build_preflight_or_creation(self):
        from artifact_budget import check
        first = self.create('first')
        with maintenance.database(self.build, True) as db:
            record = maintenance.rows(db)[first.name]
            record['reservedBytes'] = 16 * 2**30
            maintenance.save(db, first.name, record)
        with patch('shutil.disk_usage', return_value=(1000*2**30, 500*2**30, 500*2**30)):
            result = check(self.build, planned=3*2**30)
        self.assertTrue(result['allowed'], result['reasons'])
        second = self.build/'runs'/'second'
        maintenance.create_run(self.build, second, result)
        self.assertTrue(second.is_dir())
        self.assertTrue(maintenance.reserve_write(self.build, second, 0, 4*2**30)['allowed'])
        with maintenance.database(self.build) as db:
            self.assertEqual(maintenance.rows(db)[second.name]['reservedBytes'], 4*2**30)

    def test_expired_managed_recovery_has_finite_retention(self):
        path=self.create();self.close(path);self.apply()
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+100*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertEqual(result['items'][0]['expiredRecoveryTask'],path.name)
        self.assertFalse(list(self.cold.glob('*.zip')))

    def test_recovery_round_trip_and_preview_preservation(self):
        payload=bytes(range(256))*100
        path=self.create(payload=payload);self.close(path)
        preview=maintenance.maintain(self.build,now=time.time()+8*86400)
        self.assertEqual(preview['candidates'],[str(path)])
        self.assertTrue(path.exists())
        result=self.apply();self.assertEqual(result['status'],'completed')
        self.assertFalse(path.exists())
        maintenance.restore(self.build,path.name)
        self.assertEqual((path/'nested/payload.bin').read_bytes(),payload)
        self.assertFalse((path/'.finished').exists())

    def test_keep_and_active_input_lease_prevent_removal(self):
        path=self.create();self.close(path);(path/'.keep').touch()
        self.assertFalse(self.apply()['items'])
        (path/'.keep').unlink()
        other=self.build/'runs'/'consumer'
        maintenance.create_run(self.build,other,dict(plannedBytes=64*2**20),[path.name])
        fresh=maintenance.maintain(self.build,apply=True,cold=self.cold,
                                   now=time.time()+2*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertFalse(fresh['items'])
        self.close(other)
        self.assertFalse(self.apply()['status']=='blocked')
        self.assertFalse(path.exists())

    def test_review_releases_only_the_sealed_source_copy(self):
        # The fixture uses synthetic bytes in a disposable, independent Git repository.
        def git(*args):
            return subprocess.check_output(['git', '-C', str(self.root), *args]).decode().strip()

        git('init', '--quiet')
        source = self.root/'fixtures'/'one.rdc'
        source.parent.mkdir()
        source.write_bytes(b'synthetic fixture')
        git('add', '--force', '--', 'fixtures/one.rdc')
        tree = git('write-tree')
        head = git('-c', 'user.name=fixture', '-c', 'user.email=test@example.invalid',
                   'commit-tree', tree, '-m', 'synthetic fixture')
        git('update-ref', 'HEAD', head)
        path = self.create(recovery=False)
        key = 'nested/fixtures/one.rdc'
        (path/key).parent.mkdir()
        (path/key).write_bytes(source.read_bytes())
        self.close(path)
        review = {path.name: {key: 'fixtures/one.rdc'}}
        with self.assertRaises(ValueError):
            self.apply(capture_copies=review)
        source.write_bytes(b'modified')
        self.assertEqual(self.apply(accepted={path.name}, capture_copies=review)['status'], 'blocked')
        other = self.create(name='modified', recovery=False)
        (other/key).parent.mkdir()
        (other/key).write_bytes(source.read_bytes())
        self.close(other)
        self.assertEqual(self.apply(accepted={other.name},
                                    capture_copies={other.name:review[path.name]})['status'], 'blocked')
        self.assertTrue((other/key).is_file())
        source.write_bytes(b'synthetic fixture')
        (path/'.keep').touch()
        self.assertFalse(self.apply(accepted={path.name}, capture_copies=review)['items'])
        (path/'.keep').unlink()
        result = self.apply(accepted={path.name}, capture_copies=review)
        self.assertEqual(result['status'], 'completed')
        self.assertEqual(result['items'][0]['reviewedCopies'][key]['sha256'], maintenance.digest(source))
        self.assertEqual(source.read_bytes(), b'synthetic fixture')
        self.assertFalse(path.exists())

    def test_review_rejects_untracked_or_incomplete_capture_sources(self):
        subprocess.run(['git', 'init', '--quiet', str(self.root)], check=True)
        path = self.create(recovery=False)
        for file in ('a.rpd', 'b.nsight-gfx'):
            (self.root/file).write_bytes(b'test')
            (path/'nested'/file).write_bytes(b'test')
        self.close(path)
        for sources in ({'nested/a.rpd':'a.rpd'},
                        {'nested/a.rpd':'../a.rpd', 'nested/b.nsight-gfx':'b.nsight-gfx'},
                        {'nested/a.rpd':'a.rpd', 'nested/b.nsight-gfx':'b.nsight-gfx'}):
            actual = self.apply(accepted={path.name}, capture_copies={path.name:sources})
            self.assertEqual(actual['status'], 'blocked')
            self.assertTrue((path/'nested/a.rpd').is_file())
        self.assertTrue(maintenance.verification_blocked({'blocked':'Changed after seal'}, reviewed=True))

    def test_busy_process_defers_without_archiving(self):
        path=self.create();self.close(path)
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+8*86400,busy=['build'],tracked=set(),git=lambda:'same')
        self.assertEqual(result['status'],'deferred-active-work')
        self.assertFalse(self.cold.exists());self.assertTrue(path.exists())

    def test_modified_sealed_content_is_preserved_and_quarantined(self):
        path=self.create();self.close(path);(path/'nested/payload.bin').write_bytes(b'new content')
        result=self.apply();self.assertEqual(result['status'],'blocked');self.assertTrue(path.exists())
        self.assertFalse(self.apply()['candidates'])

    def test_tracked_file_and_nested_worktree_are_protected(self):
        path=self.create();self.close(path)
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+8*86400,busy=[],tracked={(path/'nested/payload.bin').resolve()},git=lambda:'same')
        self.assertEqual(result['status'],'blocked');self.assertTrue(path.exists())
        other=self.create('worktree');(other/'.git').write_text('gitdir: elsewhere')
        with self.assertRaises(ValueError):self.close(other)

    def test_archive_corruption_blocks_restore(self):
        path=self.create();self.close(path);self.apply()
        archive=next(self.cold.glob('*.zip'));archive.write_bytes(b'broken')
        with self.assertRaises(ValueError):maintenance.restore(self.build,path.name)
        self.assertFalse(path.exists())

    def test_removal_allows_unrelated_writes_and_excludes_target_leases(self):
        target = self.create('sealed-target', recovery=False)
        self.close(target)
        alias = self.build/'runs'/'intermediate'
        budget = dict(plannedBytes=1024)
        maintenance.create_run(self.build, alias, budget, inputs=[target.name])
        self.close(alias)
        other = self.build/'runs'/'other'
        original = maintenance.remove_artifact

        def remove(*args, **kwargs):
            with maintenance.database(self.build) as db:
                claimed = maintenance.rows(db)[target.name]
            self.assertEqual(claimed['status'], 'releasing')
            self.assertGreater(claimed['reservedBytes'], 0)
            maintenance.create_run(self.build, other, budget)
            for path in [target, alias]:
                with self.assertRaisesRegex(ValueError, 'held for removal'):
                    maintenance.resume(self.build, path.name)
                with self.assertRaisesRegex(ValueError, 'held for removal'):
                    maintenance.create_run(self.build, self.build/'runs'/'reader', budget, inputs=[path.name])
            with self.assertRaisesRegex(ValueError, 'held for removal'):
                maintenance.seal(self.build, target)
            self.assertTrue(maintenance.input_protected(self.build, target))
            return original(*args, **kwargs)

        with patch.object(maintenance, 'remove_artifact', side_effect=remove):
            report = self.apply(accepted={target.name})
        self.assertEqual(report['status'], 'completed')
        self.assertFalse(target.exists())
        self.assertTrue(other.is_dir())
        with maintenance.database(self.build) as db:
            released = maintenance.rows(db)[target.name]
        self.assertEqual(released['releaseBatch'], report['batchId'])
        self.assertEqual(released['status'], 'released')
        self.assertEqual(released['reservedBytes'], 0)

    def test_partial_removal_keeps_evidence_and_blocks_reuse(self):
        target = self.create(recovery=False)
        self.close(target)
        def fail(*args, **kwargs):
            (target/'nested/payload.bin').unlink()
            raise PermissionError('fixture interrupted')
        with patch.object(maintenance, 'remove_artifact', side_effect=fail):
            report = self.apply()
        self.assertEqual(report['status'], 'blocked')
        with maintenance.database(self.build) as db:
            record = maintenance.rows(db)[target.name]
        self.assertEqual(record['status'], 'blocked-release')
        self.assertEqual(record['releaseBatch'], report['batchId'])
        self.assertEqual(record['blocked'], 'fixture interrupted')
        self.assertGreater(record['reservedBytes'], 0)
        self.assertEqual(maintenance.digest(record['evidence']), record['evidenceSha256'])
        self.assertFalse(self.apply()['candidates'])
        with self.assertRaisesRegex(ValueError, 'held for removal'):
            maintenance.resume(self.build, target.name)

    def test_resume_during_archive_is_not_overwritten_or_deleted(self):
        path=self.create();self.close(path);original=maintenance.verify_archive;fired=[]
        def verify(archive,*args,**kwargs):
            result=original(archive,*args,**kwargs)
            if Path(archive).suffix=='.zip' and not fired:
                fired.append(True);maintenance.resume(self.build,path.name)
            return result
        with patch.object(maintenance,'verify_archive',side_effect=verify):self.apply()
        self.assertTrue(path.exists())
        with maintenance.database(self.build) as db:record=maintenance.rows(db)[path.name]
        self.assertEqual(record['status'],'active');self.assertIsNone(record['blocked'])

    def test_resealed_generation_is_not_deleted_by_old_candidate(self):
        path=self.create();self.close(path);original=maintenance.verify_archive;fired=[]
        def verify(archive,*args,**kwargs):
            result=original(archive,*args,**kwargs)
            if Path(archive).suffix=='.zip' and not fired:
                fired.append(True);maintenance.resume(self.build,path.name);self.close(path)
            return result
        with patch.object(maintenance,'verify_archive',side_effect=verify):self.apply()
        self.assertTrue(path.exists())
        with maintenance.database(self.build) as db:record=maintenance.rows(db)[path.name]
        self.assertEqual(record['status'],'closed');self.assertIsNone(record['blocked'])

    def test_restore_during_expiry_keeps_archive_and_reservation(self):
        path=self.create();self.close(path);self.apply();original=maintenance.digest;fired=[]
        def digest(archive):
            result=original(archive)
            if Path(archive).suffix=='.zip' and not fired:
                fired.append(True);maintenance.restore(self.build,path.name)
            return result
        with patch.object(maintenance,'digest',side_effect=digest):
            maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+100*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertTrue(path.exists());self.assertTrue(list(self.cold.glob('*.zip')))
        with maintenance.database(self.build) as db:record=maintenance.rows(db)[path.name]
        self.assertEqual(record['status'],'active');self.assertGreater(record['reservedBytes'],0)

    def test_partial_restoration_remains_counted_and_protected(self):
        path=self.create();self.close(path);self.apply()
        def partial(source,target,*args):target.write(b'partial');raise OSError('Injected storage failure')
        with patch.object(maintenance.shutil,'copyfileobj',side_effect=partial):
            with self.assertRaises(OSError):maintenance.restore(self.build,path.name)
        with maintenance.database(self.build) as db:record=maintenance.rows(db)[path.name]
        self.assertEqual(record['status'],'blocked-restore');self.assertGreater(record['reservedBytes'],0)
        self.assertTrue(path.exists());self.assertFalse(self.apply()['candidates'])

    def test_guard_stops_only_owned_child_at_volume_reserve(self):
        path = self.create()
        output = path/'write-completed'
        command = [sys.executable, '-c',
                   'from pathlib import Path; import sys, time; '
                   'Path(sys.argv[1]).touch(); time.sleep(10)', str(output)]
        total = 1000 * 2**30

        def disk_usage(_):
            free = 0 if output.exists() else 201 * 2**30
            return total, total-free, free

        with patch('shutil.disk_usage', side_effect=disk_usage):
            result = maintenance.guarded_run(self.build, path.name, command, timeout=5)
        self.assertEqual(result['status'], 'budget-stopped')
        self.assertEqual(result['reason'], 'insufficient-space')
        self.assertTrue(output.is_file())

    @unittest.skipUnless(os.name == 'nt', 'Windows process tree ownership')
    def test_guard_timeout_reaps_process_tree_when_taskkill_is_unavailable(self):
        import _winapi
        path = self.create()
        child_pid = path / 'child.pid'
        child_code = 'import time; time.sleep(6)'
        root_code = (
            'import subprocess,sys,time; from pathlib import Path; '
            "child = subprocess.Popen([sys.executable, '-c', sys.argv[2]]); "
            'Path(sys.argv[1]).write_text(str(child.pid)); time.sleep(6)'
        )
        command = [sys.executable, '-c', root_code, str(child_pid), child_code]
        run = subprocess.run

        def unavailable_taskkill(args, *positional, **keywords):
            if isinstance(args, (list, tuple)) and Path(args[0]).name.lower() == 'taskkill.exe':
                raise subprocess.TimeoutExpired(args, timeout=1)
            return run(args, *positional, **keywords)

        with patch.object(subprocess, 'run', side_effect=unavailable_taskkill):
            report = maintenance.guarded_run(self.build, path.name, command, timeout=2)
        self.assertEqual(report['status'], 'budget-stopped')
        self.assertIn('time budget exceeded', report['reason'])
        self.assertLess(report['seconds'], 5)
        try:
            handle = _winapi.OpenProcess(0x00100000, False, int(child_pid.read_text()))
        except OSError as error:
            self.assertEqual(error.winerror, 87)
        else:
            try:
                self.assertEqual(_winapi.WaitForSingleObject(handle, 1000), _winapi.WAIT_OBJECT_0)
            finally:
                _winapi.CloseHandle(handle)
        with maintenance.database(self.build) as db:
            self.assertIsNone(maintenance.rows(db)[path.name]['processPid'])

    def test_guard_caps_log_without_stopping_successful_command(self):
        path=self.create()
        command=[sys.executable,'-c',"import sys;sys.stdout.buffer.write(b'x'*(20*1024*1024))"]
        result=maintenance.guarded_run(self.build,path.name,command,timeout=5)
        self.assertEqual(result['exitCode'],0);self.assertTrue(result['logTruncated'])
        self.assertLessEqual((path/'process.log').stat().st_size,16*2**20)

    def test_restore_rejects_path_traversal_without_writing(self):
        for name in ['../outside','/absolute','a/../b','C:/outside','nested\\file']:
            with self.assertRaises(ValueError):maintenance.relative_member(name)
        with self.assertRaises(ValueError):maintenance.restore(self.build,'../outside')
        self.assertFalse((self.root/'outside').exists())

    def test_batch_limit_and_resume_invalidate_eligibility(self):
        for index in range(3):self.close(self.create('task-'+str(index)))
        with patch.dict(maintenance.POLICY,maximumBatch=2):result=self.apply()
        self.assertEqual(len(result['items']),2)
        path=self.build/'runs'/'task-2';maintenance.resume(self.build,path.name)
        self.assertFalse((path/'.finished').exists())
        fresh=maintenance.maintain(self.build,apply=True,cold=self.cold,
                                   now=time.time()+2*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertFalse(fresh['candidates'])

    def test_daily_rebuildable_cleanup_keeps_small_evidence_without_full_backup(self):
        path=self.create(payload=b'x'*200000,recovery=False)
        (path/'candidate.cpp').write_text('int main(){return 0;}')
        (path/'results.json').write_text('{"status":"isolated"}')
        self.close(path)
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+2*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertFalse(path.exists());self.assertFalse(self.cold.exists())
        self.assertIsNone(result['items'][0]['archive'])
        evidence=Path(result['items'][0]['evidence']);self.assertLess(evidence.stat().st_size,10000)
        import zipfile
        with zipfile.ZipFile(evidence) as package:
            self.assertEqual(package.read('files/candidate.cpp'),b'int main(){return 0;}')
            self.assertNotIn('files/nested/payload.bin',package.namelist())

    def test_source_larger_than_optional_evidence_budget_survives_release(self):
        source = b'rebuild source' * 700000
        task = self.create(recovery=False)
        (task/'generated.cpp').write_bytes(source)
        self.close(task)
        released = self.apply()['items'][0]
        import zipfile
        with zipfile.ZipFile(released['evidence']) as evidence:
            self.assertEqual(evidence.read('files/generated.cpp'), source)

    def test_compact_evidence_has_finite_retention(self):
        path=self.create(recovery=False);self.close(path);self.apply()
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,now=time.time()+40*86400,busy=[],tracked=set(),git=lambda:'same')
        self.assertEqual(result['items'][0]['expiredEvidenceTask'],path.name)
        self.assertFalse(list((self.build/'maintenance/evidence').glob('*.zip')))

    def test_incomplete_existing_evidence_cannot_be_sealed_as_verified(self):
        path=self.create(recovery=False);(path/'recipe.ps1').write_text('Write-Output example');self.close(path)
        with maintenance.database(self.build) as db:record=maintenance.rows(db)[path.name]
        Path(record['evidence']).write_bytes(b'incomplete zip')
        maintenance.resume(self.build,path.name)
        import zipfile
        with self.assertRaises(zipfile.BadZipFile):self.close(path)
        self.assertTrue(path.exists());self.assertFalse((path/'.finished').exists())

    def test_resealing_does_not_leave_permanent_unreferenced_evidence(self):
        path=self.create(recovery=False);self.close(path)
        with maintenance.database(self.build) as db:old=Path(maintenance.rows(db)[path.name]['evidence'])
        maintenance.resume(self.build,path.name);(path/'recipe.py').write_text('print(1)');self.close(path)
        when=time.time()-40*86400;os.utime(old,(when,when))
        result=maintenance.maintain(self.build,apply=True,cold=self.cold,busy=[],tracked=set(),git=lambda:'same')
        self.assertFalse(old.exists());self.assertTrue(path.exists())
        self.assertTrue(any('expiredUnreferencedEvidence' in i for i in result['items']))

    @unittest.skipUnless(os.name=='nt','Windows process audit')
    def test_registered_waiter_does_not_defer_the_maintenance_slot(self):
        import shared_resources
        dispatcher=shared_resources.DEFAULT_QUEUE.parent/'tools/dispatch.py'
        cmd=f'python.exe -B "{dispatcher}" run --build "{self.build}"'
        rows=[
            dict(ProcessId=os.getpid(),Name='python.exe'),
            dict(ProcessId=60001,Name='python.exe',CommandLine=cmd),
            dict(ProcessId=60002,Name='python.exe',CommandLine=cmd),
            dict(ProcessId=60003,Name='python.exe',CommandLine=f'python.exe "{self.build}/test.py"'),
        ]
        sample=subprocess.CompletedProcess([],0,json.dumps(rows), '')
        with patch.object(maintenance.subprocess,'run',return_value=sample), patch.object(maintenance,'pending_dispatchers',return_value={60001,60003}):
            active=maintenance.active_processes(self.build)
        self.assertEqual([item['pid'] for item in active],[60002,60003])

    def test_empty_process_audit_fails_closed(self):
        import subprocess
        with patch.object(maintenance.subprocess,'run',return_value=subprocess.CompletedProcess([],0,stdout='',stderr='')):
            with self.assertRaises(ValueError):maintenance.active_processes(self.root)

    def test_junction_or_symlink_is_rejected(self):
        path=self.create();outside=self.root/'outside';outside.mkdir()
        try:(path/'linked').symlink_to(outside,target_is_directory=True)
        except OSError:
            import _winapi
            _winapi.CreateJunction(str(outside),str(path/'linked'))
        with self.assertRaises(ValueError):self.close(path)
        self.assertTrue(outside.exists())


if __name__=='__main__':unittest.main()

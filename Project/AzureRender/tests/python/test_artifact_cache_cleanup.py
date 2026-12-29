import engine_paths  # Shared tool imports for direct runs and discovery.
import hashlib,json,os,struct,tempfile,time,unittest
from pathlib import Path
from unittest.mock import patch
from artifact_cache_cleanup import clean, payload_digest

class CacheTests(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('AZURE_TEST_ZSTD_LIBRARY'), 'project zstd library not selected')
    def test_compressed_v2_verifies_a_single_complete_checksummed_frame(self):
        from artifact_cache_cleanup import ZstdDecoder
        decoder = ZstdDecoder(Path(os.environ['AZURE_TEST_ZSTD_LIBRARY']))
        source = b'source bytes' * 6000
        frame = bytes.fromhex('28b52ffda440190100a5000060736f7572636520627974657301003119cf4b127d6dbd08')
        with tempfile.TemporaryDirectory() as d:
            cache = Path(d) / '42.azcache'
            def write(payload):
                cache.write_bytes(b'AZCACHE2' + struct.pack('<QQQQ', 42, len(source), len(payload), 1) + payload)
            write(frame)
            _, digest, _ = payload_digest(cache, float('inf'), decoder=decoder)
            self.assertEqual(digest, hashlib.sha256(source).hexdigest())
            for invalid in (frame[:-1], frame + frame, frame[:-1] + bytes([frame[-1] ^ 1])):
                write(invalid)
                with self.assertRaises(ValueError):
                    payload_digest(cache, float('inf'), decoder=decoder)

    def test_raw_v2_payload_and_header_are_verified(self):
        with tempfile.TemporaryDirectory() as d:
            cache = Path(d) / '42.azcache'
            payload = b'source bytes' * 6000
            header = b'AZCACHE2' + struct.pack('<QQQQ', 42, len(payload), len(payload), 0)
            cache.write_bytes(header + payload)
            observed_header, observed_digest, _ = payload_digest(cache, float('inf'))
            self.assertEqual(observed_header, header.hex())
            self.assertEqual(observed_digest, hashlib.sha256(payload).hexdigest())
            cache.write_bytes(header[:-8] + struct.pack('<Q', 1) + payload)
            with self.assertRaises(ValueError):
                payload_digest(cache, float('inf'))
            cache.write_bytes(header + payload[:-1])
            with self.assertRaises(ValueError):
                payload_digest(cache, float('inf'))

    def test_remaining_budget_skips_payload_hashing(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);run=root/'build/runs/legacy';run.mkdir(parents=True)
            current=root/'current';current.mkdir();project=current/'project.azureproject';project.write_text('{}')
            source=current/'model.glb';source.write_bytes(b'payload')
            cache=run/'old/.azure/cache/id/42.azcache';cache.parent.mkdir(parents=True)
            cache.write_bytes(b'AZCACHE1'+struct.pack('<QQ',42,7)+b'payload')
            stamp=time.time()-3*86400;os.utime(cache,(stamp,stamp))
            catalog=root/'catalog.json';catalog.write_text(json.dumps(dict(root=str(run),items=[dict(path=str(cache),bytes=cache.stat().st_size)])))
            lock=root/'lock.json';lock.write_text(json.dumps(dict(project={str(project):hashlib.sha256(project.read_bytes()).hexdigest(),str(source):hashlib.sha256(source.read_bytes()).hexdigest()})))
            with patch('artifact_cache_cleanup.payload_digest',side_effect=AssertionError('Unusable quota must skip payload I/O')) as payload:
                result=clean(root,catalog,lock,apply=True,limit_bytes=30,busy=[],tracked=set())
            payload.assert_not_called();self.assertTrue(cache.exists());self.assertFalse(result['items'])

    def test_catalog_parent_traversal_is_rejected(self):
        from artifact_maintenance import real_path
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);outside=root/'outside';outside.mkdir()
            with self.assertRaises(ValueError):real_path(root/'build/runs/legacy/../../../outside')
            self.assertTrue(outside.exists())

    def test_only_identical_old_generated_copies_are_removed(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);run=root/'build/runs/legacy';run.mkdir(parents=True)
            current=root/'current';current.mkdir();project=current/'project.azureproject';project.write_text('{}')
            source=current/'model.glb';source.write_bytes(b'canonical payload')
            cache=run/'old-project/.azure/cache/asset/42.azcache';cache.parent.mkdir(parents=True)
            cache.write_bytes(b'AZCACHE1'+struct.pack('<QQ',42,source.stat().st_size)+source.read_bytes())
            when=time.time()-3*86400;os.utime(cache,(when,when));(run/'.keep').touch()
            unknown=cache.with_name('43.azcache');unknown.write_bytes(b'AZCACHE1'+struct.pack('<QQ',43,3)+b'old');os.utime(unknown,(when,when))
            catalog=root/'catalog.json';catalog.write_text(json.dumps(dict(root=str(run),items=[dict(path=str(p),bytes=p.stat().st_size) for p in [cache,unknown]])))
            lock=root/'lock.json';lock.write_text(json.dumps(dict(project={str(project):hashlib.sha256(project.read_bytes()).hexdigest(),str(source):hashlib.sha256(source.read_bytes()).hexdigest()})))
            from artifact_maintenance import write_json
            write_json(root/'build/maintenance/cache-cleanup-daily-budget.json',dict(date=time.strftime('%Y-%m-%d'),reservedBytes=10*2**30))
            result=clean(root,catalog,lock,apply=True,busy=[],tracked=set())
            self.assertFalse(cache.exists());self.assertTrue(unknown.exists());self.assertEqual(source.read_bytes(),b'canonical payload')
            self.assertEqual(result['items'][0]['canonicalSource'],str(source));self.assertFalse(result['wholeRunBackupCreated'])

    def test_current_project_cache_and_tracked_content_are_kept(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);run=root/'build/runs/legacy';run.mkdir(parents=True);project=run/'project.azureproject';project.write_text('{}')
            source=run/'source.glb';source.write_bytes(b'payload');cache=run/'.azure/cache/id/1.azcache';cache.parent.mkdir(parents=True);cache.write_bytes(b'AZCACHE1'+struct.pack('<QQ',1,7)+b'payload')
            when=time.time()-3*86400;os.utime(cache,(when,when));catalog=root/'catalog.json';catalog.write_text(json.dumps(dict(root=str(run),items=[dict(path=str(cache),bytes=cache.stat().st_size)])))
            lock=root/'lock.json';lock.write_text(json.dumps(dict(project={str(project):hashlib.sha256(project.read_bytes()).hexdigest(),str(source):hashlib.sha256(source.read_bytes()).hexdigest()})))
            result=clean(root,catalog,lock,apply=True,busy=[],tracked={cache.resolve()});self.assertTrue(cache.exists());self.assertFalse(result['items'])

if __name__=='__main__':unittest.main()

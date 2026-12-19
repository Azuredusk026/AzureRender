import gzip
import importlib.util
import json
from pathlib import Path
import unittest

SPEC = importlib.util.spec_from_file_location('audit', Path(__file__).resolve().parents[1] / 'tools/archive_audit.py')
audit = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(audit)


class ArchiveAuditTests(unittest.TestCase):
    def test_summary_includes_every_accepted_block(self):
        archive = audit.HERE / 'delivery/2026-12-13/DMT2309242_Evidence.zip'
        if not archive.exists():
            self.skipTest('Original manuscript evidence bundle is local')
        report = audit.audit(archive, audit.HERE / 'evidence/2026-12-19-pixel7')
        self.assertEqual(sum(len(blocks) for blocks in report.pop('blocks').values()), 50)
        self.assertEqual(report, json.loads((audit.HERE / 'evidence/2026-12-20-review/summary.json').read_bytes()))

    def test_rejects_tampered_source_and_path(self):
        directory = audit.HERE / 'evidence/2026-12-19-pixel7'
        item = json.loads((directory / 'index.json').read_bytes())[0]['runs'][0]
        raw = (directory / item['raw']).read_bytes()
        with self.assertRaisesRegex(ValueError, 'fingerprint'):
            audit.summarize(raw, 'corrupt', item['path'], item['image'])
        wrong = next(name for name in audit.PATHS if name != item['path'])
        with self.assertRaisesRegex(ValueError, 'workload'):
            audit.summarize(raw, audit.digest(gzip.decompress(raw)), wrong, item['image'])

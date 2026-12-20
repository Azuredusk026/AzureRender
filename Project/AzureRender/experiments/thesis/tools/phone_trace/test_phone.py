"""Use real qualification and archive records. Empty traces must not produce time samples."""
import gzip
import os
from pathlib import Path
import tempfile
import unittest

import phone_trace as f

PIXEL7 = f.EVIDENCE/"2026-12-19-pixel7"


class OfflineChecks(unittest.TestCase):
    def test_native_reports(self):
        for name,file in [("pixel7",PIXEL7/"cap.json"),("pixel6",f.EVIDENCE/"pixel6-qualification/pixel6-capabilities.json")]:
            cap = f.read(file)
            f.qualify(cap,name)
            with self.assertRaises(ValueError):
                f.qualify(cap,"pixel7" if name=="pixel6" else "pixel6")
            cap["devices"][0]["dynamicRenderingLocalRead"] = False
            with self.assertRaises(ValueError):
                f.qualify(cap,name)

    def test_all_three_reference_images_and_raw_conditions(self):
        sample = next(x for x in f.read(PIXEL7/"index.json") if x["block"]==32 and x["accepted"])
        rows = sample["runs"]
        self.assertEqual([r["path"] for r in rows], list(f.PATHS))
        spec = {"imageSha256":rows[0]["image"]}
        for row in rows:
            raw = gzip.decompress((PIXEL7/row["raw"]).read_bytes())
            result = f.check_sample(raw, row["image"],"pixel7",row["path"],spec)
            self.assertEqual(result["rawSha256"],row["sha256"])
            with self.assertRaises(ValueError):
                f.check_sample(raw,"","pixel7",row["path"],spec)
            with self.assertRaises(ValueError):
                f.check_sample(raw,row["image"],"pixel6",row["path"],spec)

    def test_wrong_workload(self):
        row = next(x for x in f.read(PIXEL7/"index.json") if x["block"]==1 and x["accepted"])["runs"][0]
        raw = gzip.decompress((PIXEL7/row["raw"]).read_bytes())
        with self.assertRaisesRegex(ValueError,"workload"):
            f.check_sample(raw,row["image"],"pixel7",row["path"],dict(imageSha256=row["image"]))

    @unittest.skipUnless(os.environ.get("AZURE_PERFETTO_PROCESSOR"),"Requires Perfetto CLI and Python protobufs")
    def test_schema_and_missing_data(self):
        from google.protobuf import text_format
        from perfetto.protos.perfetto.trace.perfetto_trace_pb2 import TraceConfig,Trace
        config = text_format.Parse((f.HERE/"phone.pbtxt").read_text(),TraceConfig())
        self.assertEqual(config.duration_ms,1000*f.DURATION)
        self.assertEqual(len(config.data_sources),2)
        self.assertIn("power/gpu_frequency",config.data_sources[0].config.ftrace_config.ftrace_events)
        with tempfile.TemporaryDirectory() as td:
            file = Path(td)/"empty.pftrace"
            file.write_bytes(Trace().SerializeToString())
            record = f.analyze(file,1,Path(os.environ["AZURE_PERFETTO_PROCESSOR"]),file.with_suffix(".csv"))
            self.assertFalse(record["targetObserved"])
            self.assertEqual(record["slices"],0)
            self.assertFalse(record["gpuFrequencyLabelObserved"])


if __name__=="__main__":
    unittest.main()

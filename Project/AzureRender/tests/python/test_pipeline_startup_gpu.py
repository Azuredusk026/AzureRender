"""Measure identical offscreen views in isolated cold, warm and synchronous processes."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


def measure(executable, shader, root, mode):
    result = subprocess.run([executable, shader, root, mode], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, encoding="utf-8", errors="replace", timeout=125)
    print(result.stdout, flush=True)
    result.check_returncode()
    if "validationErrors=0 liveBuffers=0 liveImages=0" not in result.stdout:
        raise RuntimeError(f"{mode} did not close its validation fixture")
    records = [json.loads(line) for line in result.stdout.splitlines() if line.startswith('{"compute":')]
    if len(records) != 1 or records[0]["mode"] != mode:
        raise RuntimeError(f"Missing {mode} startup metrics")
    return records[0]


def run(executable, shader):
    with tempfile.TemporaryDirectory(prefix="pipeline-startup-") as folder:
        root = Path(folder)
        cold, warm, sync = [measure(executable, shader, root, mode) for mode in ("cold", "warm", "sync")]
        for field in ("device", "driver", "profile", "requests", "graphics", "compute", "pixels"):
            if not cold[field] == warm[field] == sync[field]:
                raise RuntimeError(f"Different {field} invalidates the comparison")
        if cold["loaded"] or not cold["stored"] or warm["loaded"] != cold["stored"]:
            raise RuntimeError("Warm process did not consume the cold process cache")
        if sync["uploadBytes"] or warm["uploadBytes"] != cold["uploadBytes"]:
            raise RuntimeError("Expected equivalent streaming loads and a synchronous control")
        if not all(0 <= row["hits"] <= row["feedback"] <= row["requests"] for row in (cold, warm, sync)):
            raise RuntimeError("Invalid driver feedback")
        # Drivers are free to ignore the cache. Report measured hits and latency
        # without turning either into a platform-specific correctness criterion.
        print(json.dumps({"cold": cold, "warm": warm, "sync": sync, "pixelsEqual": True}))


if __name__ == "__main__":
    run(*sys.argv[1:])

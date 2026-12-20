"""Protocol fixture: initialize correctly, then stop consuming input."""
import json
from pathlib import Path
import subprocess
import sys
import time


if len(sys.argv) > 1 and sys.argv[1] == "--nested":
    # Reproduce a provider launcher whose child inherits the protocol pipes.
    sys.exit(subprocess.call([sys.executable, __file__, "--worker", sys.argv[2]],
                             stdin=sys.stdin, stdout=sys.stdout, stderr=sys.stderr))

row = json.loads(sys.stdin.buffer.readline())
print(json.dumps(dict(jsonrpc="2.0", id=row["id"], result=dict(protocolVersion=1))), flush=True)
if len(sys.argv) > 1 and sys.argv[1] == "--worker":
    if not sys.stdin.buffer.read(1):
        sys.exit(1)
    Path(sys.argv[2]).touch(exist_ok=False)
time.sleep(2)

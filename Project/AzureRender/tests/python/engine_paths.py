"""Locate engine inputs independently of the test working directory."""
from pathlib import Path
import sys

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parents[1]
TOOLS = ROOT / "tools"

# Direct invocation and unittest discovery both put the test directory first.
# Keep that precedence for other test modules and expose the shared tool APIs.
for directory in (TOOLS, ROOT):
    if str(directory) not in sys.path:
        sys.path.insert(1, str(directory))

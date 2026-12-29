"""Compatibility entry for tools/cli/maintenance/verify_evolution_coverage.py."""
from pathlib import Path
import sys

tools = str(Path(__file__).resolve().parent)
if tools not in sys.path:
    sys.path.insert(0, tools)
from cli import forward

forward(globals(), "maintenance")

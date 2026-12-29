"""Compatibility entry for tools/cli/assets/generate_shader_types.py."""
from pathlib import Path
import sys

tools = str(Path(__file__).resolve().parent)
if tools not in sys.path:
    sys.path.insert(0, tools)
from cli import forward

forward(globals(), "assets")

"""Run the Windows editor input checks, including relative mouse capture and native pickers."""

import argparse
import ctypes
import json
from pathlib import Path
import time

from test_editor_native_viewport import run as check_viewport


def run(executable, output, workflow):
    # Both entry points must acquire the owned GLFW window before issuing input.
    # The viewport driver also checks relative movement while GLFW hides the pointer.
    result = check_viewport(executable, output, workflow)
    for check in ("tools", "singleOnlySelects", "doubleFrames", "fFrames", "rightLook", "flight",
                  "flightRelease", "outsideRelease", "focusRelease", "resize", "nativeFileChoose",
                  "nativeDirectoryChoose", "nativeCancel", "utf8Path", "contentPreserved"):
        assert result[check], (workflow, check)
    return result


if __name__ == "__main__":
    assert ctypes.WinDLL("user32").SetProcessDPIAware()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    root = args.output.resolve() / ("run-" + str(time.time_ns()))
    results = [run(args.executable.resolve(), root / workflow, workflow)
               for workflow in ("exploration", "inspector")]
    (root / "summary.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    print(json.dumps(results))

"""Check a shader catalog against the same native structures as CTest."""

import argparse
import os
from pathlib import Path
import subprocess

from engine_paths import BUILD


def run(catalog, validator=None):
    executable = "AzureSceneMaterialFrameTests" + (".exe" if os.name == "nt" else "")
    # The catalog names shader binaries only. Select the program from the test build.
    binary = Path(validator) if validator else BUILD / executable
    if not binary.is_file():
        raise FileNotFoundError(f"Build AzureSceneMaterialFrameTests or pass --validator. Missing {binary}")
    subprocess.run([str(binary.resolve()), str(Path(catalog).resolve(strict=True))], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("--validator", type=Path, help="Path to a built AzureSceneMaterialFrameTests")
    args = parser.parse_args()
    run(args.catalog, args.validator)

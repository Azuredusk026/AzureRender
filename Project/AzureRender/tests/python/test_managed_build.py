"""Run the CoreCLR host in a private workspace and release the engine DLL after exit."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def run() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--tester", required=True, type=Path)
    parser.add_argument("--artifacts", required=True, type=Path)
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--sdk", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="azure managed ") as temporary:
        env = dict(os.environ, TEMP=temporary, TMP=temporary, TMPDIR=temporary)
        env["AZURERENDER_CSHARP_AUTOBUILD"] = "1" if args.sdk else "0"
        if args.sdk:
            # A real file-logger diagnostic, including a Windows drive letter,
            # a space, a line number and a localized error prefix.
            project = Path(temporary) / "MSBuild invalid.proj"
            project.write_text('<Project>\n  <Import Project="missing.targets" />\n</Project>\n', encoding="utf-8")
            log = project.with_suffix(".errors")
            result = subprocess.run(
                [args.sdk, "msbuild", project, "-nologo", "-noAutoResponse", "-nodeReuse:false",
                 f"-flp:LogFile={log};ErrorsOnly;Encoding=UTF-8"],
                cwd=temporary, env=env, capture_output=True, timeout=25, check=False)
            if not result.returncode or not log.is_file() or "MSB4019" not in log.read_text(encoding="utf-8-sig"):
                raise RuntimeError(f"Expected MSB4019 from the .NET SDK: {result.stdout!r} {result.stderr!r}")
            env["AZURE_TEST_MSBUILD_PROJECT"] = str(project)
        subprocess.run([args.tester, args.artifacts, args.compiler], env=env, check=True, timeout=65)
    if Path(temporary).exists():
        raise RuntimeError("Managed test workspace is still in use")


if __name__ == "__main__":
    run()

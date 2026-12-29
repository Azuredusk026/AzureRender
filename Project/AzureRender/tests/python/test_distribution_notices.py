"""Install the notice component and compare its contents with the configured build."""

import engine_paths
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import build_game


def check_install(cmake, build, config, data_dir, ports):
    if data_dir.is_absolute() or ".." in data_dir.parts:
        raise ValueError("A relative install data directory is required for the isolated check")
    source = engine_paths.ROOT
    required = {"FSR1-LICENSE.txt", "NotoSansCJK-LICENSE.txt", "NanoSVG-LICENSE.txt",
                "ktx/Apache-2.0.txt", "compressed-audio/opus-LICENSE.txt"}
    if ports:
        dependencies = build_game.read_json(source / "vcpkg.json")["dependencies"]
        for dependency in dependencies:
            name = dependency if isinstance(dependency, str) else dependency["name"]
            required.add(name + "-LICENSE.txt")

    with tempfile.TemporaryDirectory(prefix="azure_notices_") as directory:
        prefix = Path(directory)
        result = subprocess.run([cmake, "--install", build, "--config", config, "--prefix", prefix,
                                 "--component", "AzureNotices"], stdout=subprocess.PIPE)
        if result.returncode:
            print(result.stdout.decode("utf-8", errors="replace"))
            result.check_returncode()
        share = prefix / data_dir / "AzureRender"
        metadata = build_game.read_json(share / "runtime-build.json")
        notices = metadata["noticeDigests"]
        folder = share / "licenses"
        actual = {p.relative_to(folder).as_posix(): build_game.digest(p)
                  for p in folder.rglob("*") if p.is_file()}
        if actual != notices:
            raise RuntimeError("Installed notices do not match runtime-build.json")
        if not required <= actual.keys():
            raise RuntimeError(f"Missing distribution notices: {sorted(required - actual.keys())}")
        if ports:
            build_game.verify_notices(share, metadata)
            for port in ("ozz-animation", "vulkan-memory-allocator"):
                if actual[port + "-LICENSE.txt"] != build_game.digest(ports / port / "copyright"):
                    raise RuntimeError("Port notice mismatch: " + port)
        if actual["FSR1-LICENSE.txt"] != build_game.digest(source / "shaders/third_party/fsr1/license.txt"):
            raise RuntimeError("Shader notice mismatch")
        print(json.dumps({"configuration": config, "notices": len(actual), "required": len(required)}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--config", required=True)
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument("--ports", type=Path)
    args = parser.parse_args()
    check_install(args.cmake, args.build, args.config, args.data_dir, args.ports)

"""Locate engine inputs independently of the test working directory."""
import os
from pathlib import Path
import shutil
import sys

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parents[1]
TOOLS = ROOT / "tools"
BUILD = Path(os.environ.get("AZURE_TEST_BUILD_DIR", ROOT / "build/ninja-msvc-release"))

# Direct invocation and unittest discovery both put the test directory first.
# Keep that precedence for other test modules and expose the shared tool APIs.
for directory in (TOOLS, ROOT):
    if str(directory) not in sys.path:
        sys.path.insert(1, str(directory))


def compiler(cache_name, executable):
    """Use the registered tool, its configured CMake path, or the active SDK."""
    explicit = os.environ.get(cache_name)
    if explicit:
        return Path(explicit)
    cache = BUILD / "CMakeCache.txt"
    if cache.is_file():
        for row in cache.read_text(encoding="utf-8").splitlines():
            if row.startswith(cache_name + ":FILEPATH="):
                value = row.partition("=")[2]
                if value and not value.endswith("-NOTFOUND"):
                    return Path(value)
    sdk = os.environ.get("VULKAN_SDK")
    found = shutil.which(executable, path=str(Path(sdk) / "Bin")) if sdk else None
    return Path(found or shutil.which(executable) or executable)

"""Create disposable Git history without nesting a repository in managed test files."""
from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
import tempfile
from unittest.mock import patch


@contextmanager
def temporary_git_checkout():
    fixtures = Path(__file__).resolve().parents[1] / "build/maintenance/tests"
    fixtures.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=fixtures) as directory:
        root = Path(directory)
        checkout = root / "checkout"
        checkout.mkdir()
        # CTest on Windows can drop empty GIT_CONFIG_VALUE_n variables while
        # forwarding the count. The disposable repository has no host overrides.
        with patch.dict(os.environ, GIT_DIR=str(root / "history"),
                        GIT_WORK_TREE=str(checkout), GIT_CONFIG_COUNT="0"):
            subprocess.run(["git", "-C", str(checkout), "init", "-q"], check=True)
            yield checkout

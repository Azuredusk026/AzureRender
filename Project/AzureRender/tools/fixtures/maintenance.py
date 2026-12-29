"""Scratch workspaces for tests that intentionally create Git data and links."""
from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
import tempfile
from unittest.mock import patch


def temporary_workspace():
    """Keep synthetic protection cases out of the guarded run that executes the tests."""
    fixtures = Path(__file__).resolve().parents[2] / "build/maintenance/tests"
    fixtures.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(dir=fixtures)


@contextmanager
def temporary_git_checkout():
    with temporary_workspace() as directory:
        root = Path(directory)
        checkout = root / "checkout"
        checkout.mkdir()
        # CTest on Windows can drop empty GIT_CONFIG_VALUE_n variables while
        # forwarding the count. The disposable repository has no host overrides.
        with patch.dict(os.environ, GIT_DIR=str(root / "history"),
                        GIT_WORK_TREE=str(checkout), GIT_CONFIG_COUNT="0"):
            subprocess.run(["git", "-C", str(checkout), "init", "-q"], check=True)
            yield checkout

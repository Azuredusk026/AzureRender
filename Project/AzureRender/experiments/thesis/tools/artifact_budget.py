"""Forward thesis write estimates to the primary checkout's budget CLI."""
from pathlib import Path
import subprocess
import sys


def main():
    common_dir = subprocess.check_output(
        ["git", "-C", str(Path(__file__).resolve().parent), "rev-parse",
         "--path-format=absolute", "--git-common-dir"],
        text=True, encoding="utf-8",
    ).strip()
    shared_cli = Path(common_dir).parent / "Project/AzureRender/tools/artifact_budget.py"
    return subprocess.call([sys.executable, "-B", str(shared_cli), *sys.argv[1:]])


if __name__ == "__main__":
    sys.exit(main())

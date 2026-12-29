"""Check newly staged AzureRender paths without walking the build tree."""
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def problem(name):
    path = PurePosixPath(name)
    area = path.parts[0]
    if path.parent == PurePosixPath("tools") and path.match("test_*.py"):
        return "通用 Python 回归应放入 tests/python/"
    if area in {"build", "captures", "runs"} or "__pycache__" in path.parts:
        return "生成目录应由任务管理"
    if area in {"src", "tests", "tools", "shaders"} and path.suffix.lower() in {
        ".obj", ".pdb", ".ilk", ".spv", ".azpc", ".azcache", ".pyc", ".rdc"
    }:
        return "编译或采集产物应放入构建区"
    if area == "tools" and path.suffix == ".py" and not re.fullmatch(
        r"[a-z][a-z0-9_]*|__init__|__main__", path.stem
    ):
        return "Python 文件名应使用小写下划线"
    if area in {"src", "tests"} and path.suffix in {".cpp", ".hpp"}:
        if not re.fullmatch(r"[A-Z][A-Za-z0-9]*", path.stem):
            return "C++ 文件名应使用大驼峰"
    if area == "shaders" and not re.fullmatch(r"[a-z0-9_]+(?:\.[a-z0-9_]+)+", path.name):
        return "着色器应使用小写下划线和扩展名"
    if path.parent.as_posix() in {"docs/development", "docs/architecture"}:
        if path.suffix == ".md" and path.name != "README.md" and not re.fullmatch(
            r"[a-z0-9]+(?:-[a-z0-9]+)*", path.stem
        ):
            return "主题文档名应使用小写短横线"
    return None


def main():
    data = subprocess.check_output(
        ["git", "diff", "--cached", "--relative", "--no-renames",
         "--diff-filter=A", "--name-only", "-z", "--", "."], cwd=ROOT
    )
    names = [n for n in data.decode("utf-8").split("\0") if n]
    errors = [(n, message) for n in names if (message := problem(n))]
    for name, message in errors:
        print(f"{name}  {message}", file=sys.stderr)
    print(f"检查新增路径 {len(names)} 项，发现 {len(errors)} 项问题")
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())

"""Execute a frozen Python tool with its original sibling imports available."""
from pathlib import Path
from importlib.util import find_spec
import runpy
import sys


def main(argv):
    root = Path(__file__).resolve().parent
    if not argv:
        raise SystemExit("Usage: python archive/run.py <collection>/<file>.py [arguments...]")
    source = (root / argv[0]).resolve()
    if (not source.is_relative_to(root) or source.suffix != ".py" or not source.is_file()
            or source.relative_to(root).parts[0] not in {"npr_room", "endfield_native"}):
        raise SystemExit("Expected a frozen Python entry under npr_room or endfield_native")
    tools = root.parent / "tools"
    sys.path[:0] = [str(source.parent), str(root), str(tools), str(root.parent)]
    if source.is_relative_to(root / "npr_room"):
        sys.path.append(str(root.parent / "tests/python"))
    # Package-relative imports and direct sibling imports both occur in the archive.
    # Resolve the requested file explicitly before running it as a module.
    sys.dont_write_bytecode = True
    module = ".".join(source.relative_to(root).with_suffix("").parts)
    spec = find_spec(module)
    if not spec or not spec.origin or Path(spec.origin).resolve() != source:
        raise SystemExit("The requested archive module resolves to a different file")
    sys.argv[:] = [str(source), *argv[1:]]
    runpy.run_module(module, run_name="__main__", alter_sys=True)


if __name__ == "__main__":
    main(sys.argv[1:])

"""Run every standalone Unity script check in a fresh state of the selected engine Lua DLL."""
import argparse
from pathlib import Path
import os

from catalog_evidence import HERE, execute, literal


def check(library):
    files = sorted(HERE.glob("check_*.lua"))
    if not files:
        raise ValueError("No Lua checks discovered")
    for path in files:
        name = path.relative_to(Path.cwd()).as_posix()
        try:
            execute(library, f"dofile({literal(name)})\nreturn 'true'")
        except ValueError as error:
            raise RuntimeError(f"{name}: {error}") from error
        print("PASS", path.name)
    print(f"Passed {len(files)} Lua checks")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    dll = parser.parse_args().library.resolve(strict=True)
    os.chdir(HERE.parents[2])
    check(dll)

"""Resolve legacy npr_room imports without adding the archive to sys.path."""
from pathlib import Path

__path__ = [str(Path(__file__).resolve().parents[1] / "archive" / "npr_room")]
if __spec__ is not None:
    __spec__.submodule_search_locations = __path__

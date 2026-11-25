"""Stage a room UI change without modifying the source project's mounted media."""
from contextlib import contextmanager
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.room_geometry import copy_room_asset


def replace_once(text, marker, replacement):
    if text.count(marker) != 1:
        raise ValueError(f"Room UI contract changed: {marker}")
    return text.replace(marker, replacement)


@contextmanager
def room_copy(room, output):
    if output.resolve().is_relative_to(room.resolve()) or output.exists():
        raise ValueError("Use a new project directory outside the input room")
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        project = Path(temporary) / "room"
        shutil.copytree(room / "assets", project / "assets", copy_function=copy_room_asset,
                        ignore=shutil.ignore_patterns(".azure"))
        shutil.copyfile(room / "project.azureproject", project / "project.azureproject")
        for receipt in room.glob("*-receipt.json"):
            shutil.copyfile(receipt, project / receipt.name)
        yield project
        publish_directory(project, output)

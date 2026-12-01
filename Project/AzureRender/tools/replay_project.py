"""Stage an isolated project for successive validation replays."""
from pathlib import Path
import shutil


def stage_replay_project(source, destination):
    source = Path(source).resolve()
    destination = Path(destination)
    metadata = source / '.azure'

    def ignore_source_cache(directory, _names):
        return ['cache'] if Path(directory) == metadata else []

    shutil.copytree(source, destination, ignore=ignore_source_cache)
    return destination

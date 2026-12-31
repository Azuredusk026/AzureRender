"""Stage an independent example for a UI test without editing the source."""
import json
from pathlib import Path
import shutil
import uuid


def stage_example(source: Path, destination: Path) -> Path:
    source, destination = source.resolve(), destination.resolve()
    assert not destination.is_relative_to(source) and not destination.exists()
    destination.mkdir(parents=True)
    shutil.copytree(source / 'assets', destination / 'assets', ignore=shutil.ignore_patterns('.azure', '*.tmp'))
    for name in ('config/engine-settings.json', 'GAME-GUIDE.md', 'QUALITY.json'):
        if (source / name).is_file():
            (destination / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source / name, destination / name)
    descriptor = json.loads((source / 'project.azureproject').read_bytes())
    descriptor.update(name=destination.name, id=str(uuid.uuid4()))
    path = destination / 'project.azureproject'
    path.write_text(json.dumps(descriptor, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    return path

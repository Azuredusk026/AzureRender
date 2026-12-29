"""Scope lifecycle checks to registered runs and live operational inputs."""
from contextlib import closing
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import sqlite3
import time

RUN = re.compile(r'(?<![\w-])(\d{8}-\d{6}-[a-z0-9-]+-[a-f0-9]{6})(?![\w-])', re.I)


def names(text):
    return set(RUN.findall(text.lower()))


def coordination(build):
    from .shared_resources import DEFAULT_BUILD, DEFAULT_QUEUE
    from .artifact_pressure import shared_build
    if shared_build(Path(build).resolve()) == Path(DEFAULT_BUILD).resolve():
        return Path(DEFAULT_QUEUE).parent
    return None


def launch_shortcuts(launch):
    """Include nested sample and rollback shortcuts without following junctions."""
    pending = [launch]
    while pending:
        with os.scandir(pending.pop()) as entries:
            for entry in entries:
                if entry.is_dir(follow_symlinks=False):
                    info = entry.stat(follow_symlinks=False)
                    if not getattr(info, 'st_file_attributes', 0) & 0x400:
                        pending.append(entry.path)
                elif entry.name.lower().endswith('.lnk') and entry.is_file(follow_symlinks=False):
                    yield Path(entry.path)


def runtime_names(build, home=None):
    """Read only launch/lock data. Documentation links are not input leases."""
    home = coordination(build) if home is None else Path(home)
    result = set()
    if not home:
        return result
    launch = home / 'FINAL_LAUNCH'
    for file in [home / 'ACTIVE_RELEASE.json', launch / 'delivery-lock.json',
                 *launch_shortcuts(launch),
                 *launch.glob('checks/*.cmd')]:
        if file.is_file():
            # Extract ASCII run identifiers from ANSI and UTF-16 shortcut fields.
            result.update(names(file.read_bytes().replace(b'\x00', b'').decode('latin1')))
        elif file.suffix == '.json':
            raise ValueError(f'Missing runtime protection inventory: {file}')
    return result | queued_names(home)


def queued_names(home):
    result = set()
    queue = Path(home) / 'resources'
    lease = queue / 'current.json'
    if lease.is_file():
        item = json.loads(lease.read_bytes())
        if item.get('state') == 'held':
            result.update(names(item['output']))
    database = queue / 'dispatch.sqlite3'
    if database.is_file():
        with closing(sqlite3.connect(database.as_uri() + '?mode=ro', uri=True)) as db:
            for output, in db.execute("SELECT output FROM jobs WHERE state IN ('pending','running')"):
                result.update(names(output))
    return result


def input_chain(records, roots):
    """Closed intermediate stages may still supply live installations."""
    todo = list(roots)
    seen = set()
    while todo:
        name = todo.pop()
        if name not in seen:
            seen.add(name)
            todo.extend(records.get(name, {}).get('inputs', ()))
    return seen


def pinned_path(build):
    return Path(build) / 'maintenance' / 'pinned-runs.json'


def _parse_expiry(value):
    if value is None or value == '':
        return None
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        return float(value)
    if isinstance(value, str):
        text = value.strip()
        if len(text) == 10 and text[4] == '-' and text[7] == '-':
            dt = datetime.fromisoformat(text).replace(tzinfo=timezone.utc)
            return dt.timestamp() + 86400
        dt = datetime.fromisoformat(text.replace('Z', '+00:00'))
        if dt.tzinfo is None:
            dt = dt.replace(tzinfo=timezone.utc)
        return dt.timestamp()
    raise ValueError(f'Invalid pinned expiresAt value: {value!r}')


def pinned_names(build, *, now=None):
    path = pinned_path(build)
    if not path.is_file():
        return set()
    data = json.loads(path.read_text(encoding='utf-8'))
    entries = data.get('pinned') if isinstance(data, dict) else None
    if not isinstance(entries, dict):
        raise ValueError(f'Invalid pinned runs registry: {path}')
    current = time.time() if now is None else now
    result = set()
    for name, meta in entries.items():
        if not isinstance(name, str) or not name or not isinstance(meta, dict):
            raise ValueError(f'Invalid pinned run in registry: {path}')
        expires = _parse_expiry(meta.get('expiresAt'))
        if expires is None or expires > current:
            result.add(name)
    return result


def protected(build, records, *, now=None):
    pinned = runtime_names(build) | pinned_names(build, now=now)
    live = {name for name, record in records.items() if record.get('processPid')}
    # Waiting jobs hold their dependencies even before a process claims a run.
    home = coordination(build)
    if home:
        live |= queued_names(home)
    if live:
        pinned |= input_chain(records, live)
    return pinned


def occupied(processes, target=None):
    """Unknown audit records remain fail-closed, including on unsupported platforms."""
    return [row for row in processes if not isinstance(row, dict) or 'runs' not in row
            or (target is not None and target.lower() in row['runs'])]


def command_runs(command, identifiers):
    # Include relative paths, --run and --input-run, never retain command lines.
    found = names(command)
    tokens = set(re.findall(r'[\w-]+', command.lower()))
    return sorted(found | (identifiers & tokens))


def require_dispatch(build, path, command):
    # Validate the caller against the live lease AND the running SQLite job.
    home = coordination(build)
    if not home:
        return
    binaries = {'ctest', 'azureplayer', 'azurerender', 'azureeditor', 'chart'}
    wrappers = re.compile(r'(?:^whole\d+$|(?:^|[-_])(?:ctest|gpu|benchmark|strict-host)(?:$|[-_]))')
    stems = [Path(str(arg).strip('"')).stem.lower() for arg in command]
    required = any(stem in binaries or wrappers.search(stem) for stem in stems)
    queue = home / 'resources'
    try:
        lease = json.loads((queue / 'current.json').read_bytes())
    except FileNotFoundError:
        if not required:
            return
        raise ValueError('Missing dispatch lease') from None
    if (lease.get('state') != 'held' or lease.get('pid') != os.getpid()
            or Path(lease['output']) != path):
        if not required:
            return
        raise ValueError('Use dispatch.py for a foreground GPU or CTest command')
    if not required and not (queue / 'dispatch.sqlite3').is_file():
        return
    with closing(sqlite3.connect((queue / 'dispatch.sqlite3').as_uri() + '?mode=ro', uri=True)) as db:
        jobs = db.execute("SELECT rowid FROM jobs WHERE pid=? AND state='running' AND output=?",
                          (os.getpid(), str(path))).fetchall()
        if len(jobs) != 1:
            if not required:
                return
            raise ValueError('No matching running dispatch job')
        return jobs[0][0]


def interrupted_owner(build, path, record, ticket):
    """Allow a new dispatch to take over only an exited Windows job on this run."""
    from .shared_resources import process_alive
    previous = record.get('dispatchJob')
    owner = record.get('dispatchPid')
    child = record.get('processPid')
    if (os.name != 'nt' or not all(type(v) is int and v > 0 for v in (previous, owner, child, ticket))
            or previous >= ticket or process_alive(owner) or process_alive(child)):
        return False
    # The Windows job closes with the launcher. PID reuse or a missing queue
    # receipt keeps the run busy until it can be checked independently.
    history = coordination(build) / 'resources' / 'dispatch.sqlite3'
    with closing(sqlite3.connect(history.as_uri() + '?mode=ro', uri=True, timeout=0)) as db:
        return db.execute(
            """SELECT 1 FROM jobs WHERE id=? AND pid=? AND output=? AND started IS NOT NULL
               AND state='interrupted' AND reason='Queue process exited'""",
            (previous, owner, str(path))).fetchone() is not None

"""Record one pressure request for worktrees sharing an AzureRender volume."""
from contextlib import closing, ExitStack
from functools import lru_cache
import errno
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import time
import uuid

from . import artifact_maintenance as maintenance

LOW = 100 * 2**30
HIGH = 150 * 2**30
WRITE_RESERVE = 80 * 2**30


@lru_cache(maxsize=32)
def shared_build(build):
    if tuple(x.casefold() for x in build.parts[-3:]) != ('project', 'azurerender', 'build'):
        return build
    repo = build.parents[2]
    if not (repo/'.git').exists():
        return build
    common = Path(subprocess.check_output(
        ['git','-C',str(repo),'rev-parse','--path-format=absolute','--git-common-dir'],
        text=True).strip())
    shared = common.parent / 'Project/AzureRender/build'
    # A worktree on another device has its own capacity and registry.
    if shared.is_dir() and build.stat().st_dev == shared.stat().st_dev:
        return maintenance.real_path(shared)
    return build


def state_path(build):
    return maintenance.real_path(maintenance.metadata(build) / 'volume-pressure.sqlite3')


def read_state(connection):
    row = connection.execute('SELECT payload FROM pressure WHERE id=1').fetchone()
    return json.loads(row[0]) if row else {}


def update_state(path, change):
    path.parent.mkdir(parents=True, exist_ok=True)
    with closing(sqlite3.connect(path, timeout=5)) as db, db:
        db.execute('BEGIN IMMEDIATE')
        db.execute('CREATE TABLE IF NOT EXISTS pressure(id INTEGER PRIMARY KEY, payload TEXT NOT NULL)')
        old = read_state(db)
        new = change(old)
        if new != old:
            db.execute('INSERT OR REPLACE INTO pressure VALUES(1,?)', (json.dumps(new),))
        return new


def work_signature(build):
    """Check index rows, retention markers and catalog identities without walking outputs."""
    from . import artifact_activity as activity
    with maintenance.database(build) as db:
        records = maintenance.rows(db)
    now = time.time()
    protected = maintenance.protected_names(records, build=build, now=now)
    pinned = activity.pinned_names(build, now=now)
    excluded = protected | activity.protected(build, records, now=now)
    candidates = []
    for name, record in records.items():
        if name in excluded:
            continue
        root = build/'runs'/name
        if record['status'] == 'closed':
            marker = root/'.finished'
            if maintenance.keep_active(root, now=now):
                continue
            if not maintenance.verification_blocked(record):
                try:
                    timestamp = marker.stat().st_mtime
                except FileNotFoundError:
                    continue
                if now - max(record['closed'], timestamp) >= record.get('retentionDays',1)*86400:
                    candidates.append((name,record.get('generation')))
            elif (not record.get('retainRecovery') and record.get('blocked') in maintenance.DRIFT_ERRORS
                  and root.is_dir()):
                try:
                    timestamp = root.stat().st_mtime
                except FileNotFoundError:
                    continue
                if now - max(record.get('closed', 0), timestamp) >= record.get('retentionDays',1)*86400:
                    candidates.append((name,'drift-blocked'))
        elif (record['status'] == 'active' and not record.get('externalConsumer')
              and not record.get('processPid') and not record.get('retainRecovery') and root.is_dir()):
            if maintenance.keep_active(root, now=now):
                continue
            try:
                timestamp = root.stat().st_mtime
            except FileNotFoundError:
                continue
            if now - max(record.get('created', 0), timestamp) >= maintenance.POLICY['staleActiveDays']*86400:
                candidates.append((name,'stale-active'))
        if record['status'] == 'released':
            for key, days in [('archive',record.get('recoveryDays',7)), ('evidence',30)]:
                if days is not None and record.get(key) and now-record['released'] >= days*86400:
                    candidates.append((name,key))
    inputs = [build/'cache/vulkan', activity.pinned_path(build)]
    for filename in ('asset-copy-cleanup-policy.json','cache-cleanup-policy.json'):
        config = maintenance.metadata(build)/filename
        inputs.append(config)
        if config.is_file():
            policy = json.loads(config.read_bytes())
            inputs.extend(Path(policy[k]) for k in ('catalog','lock'))
    identities = []
    for path in inputs:
        try:
            identities.append((str(path), path.stat().st_mtime_ns))
        except FileNotFoundError:
            continue
    key = [sorted(candidates,key=repr),sorted(protected),sorted(pinned),identities]
    return hashlib.sha256(json.dumps(key).encode()).hexdigest()


def observe(build, *, refresh=True, sampled_free=None):
    build = shared_build(Path(build).absolute())
    path = state_path(build)
    free = shutil.disk_usage(build)[2] if sampled_free is None else sampled_free
    trigger = LOW
    state = {}
    if path.exists():
        # Windows can retain the extended drive prefix during concurrent file creation.
        # SQLite expects the drive letter in a file URI, without a device authority.
        uri_path = path
        if path.drive.startswith('\\\\?\\') and path.drive.endswith(':'):
            uri_path = Path(str(path)[4:])
        with closing(sqlite3.connect(uri_path.as_uri()+'?mode=ro',uri=True)) as db:
            # A concurrent first writer can still be creating the table.
            if db.execute("SELECT 1 FROM sqlite_master WHERE name='pressure'").fetchone():
                state = read_state(db)
    if (not state.get('requestId') and free < trigger) or (state.get('requestId') and free > HIGH):
        def transition(current):
            nonlocal free
            if current != state:
                free = shutil.disk_usage(build)[2]
            if current.get('requestId') and free > HIGH:
                return dict(phase='idle',closedAt=time.time())
            if not current.get('requestId') and free < trigger:
                return dict(requestId=uuid.uuid4().hex, openedAt=time.time(), phase='requested')
            return current
        state = update_state(path, transition)
    phase = state.get('phase','idle')
    actionable = phase == 'requested'
    if phase == 'waiting' and refresh:
        if state.get('reason') in ('active-work','queued-work'):
            from .shared_resources import process_alive
            pids = state.get('pids',[])
            actionable = bool(pids) and not any(process_alive(pid) for pid in pids)
        else:
            actionable = work_signature(build) != state.get('signature')
            if not actionable and state.get('reason') == 'git-state-changed' and state.get('pids'):
                from .shared_resources import process_alive
                actionable = not any(process_alive(pid) for pid in state['pids'])
    return dict(active=bool(state.get('requestId')), actionable=actionable, phase=phase,
                requestId=state.get('requestId'), reason=state.get('reason'),
                sharedBuild=str(build), volumeFreeBytes=free,
                triggerBelowBytes=trigger, releaseAboveBytes=HIGH)


def queued_successor():
    from .shared_resources import DEFAULT_QUEUE
    path = DEFAULT_QUEUE/'dispatch.sqlite3'
    if not path.is_file():
        return None
    with closing(sqlite3.connect(path.as_uri()+'?mode=ro', uri=True)) as db:
        row = db.execute("""SELECT id,pid FROM jobs WHERE state='pending'
            AND EXISTS (SELECT 1 FROM jobs WHERE state='running' AND pid=?)
            ORDER BY priority,id LIMIT 1""", (os.getppid(),)).fetchone()
    return dict(id=row[0],pid=row[1]) if row else None


def recover(build):
    current = observe(build)
    if not current['actionable']:
        return current
    shared = Path(current['sharedBuild'])
    with ExitStack() as stack:
        try:
            stack.enter_context(maintenance.maintenance_lock(maintenance.metadata(shared)/'pressure-worker'))
        except OSError as error:
            if error.errno not in (errno.EACCES,errno.EAGAIN):
                raise
            return dict(current,actionable=False,phase='running',reason='worker-held')
        current = observe(shared)
        if not current['actionable']:
            return current
        request = current['requestId']
        def satisfied():
            return observe(shared,refresh=False)['requestId'] != request
        report = maintenance.daily(shared, True, stop=satisfied, queue_head=queued_successor)
        observed = observe(shared,refresh=False)
        if observed['requestId'] == request:
            reason = 'eligible-work-exhausted'
            pids = []
            if report['status'] == 'deferred-queued-work':
                reason = 'queued-work'
                pids = [report['managed']['queuedJob']['pid']]
            if report['status'] == 'deferred-git-state-changed':
                reason = 'git-state-changed'
                successor = queued_successor()
                if successor:
                    pids = [successor['pid']]
            if report['status'] == 'deferred-active-work':
                reason = 'active-work'
                for section in ('managed','caches','assetCopies'):
                    processes = (report.get(section) or {}).get('activeProcesses',[])
                    pids.extend(p['pid'] for p in processes if isinstance(p,dict) and p.get('pid'))
            with maintenance.database(shared) as db:
                records = maintenance.rows(db)
            report['excluded'] = dict(
                activeInputs=len(maintenance.protected_names(records, build=shared)),
                verificationBlocked=sum(maintenance.verification_blocked(row) for row in records.values()),
                protectedCatalogs=[key for key in ('caches','assetCopies')
                                   if (report.get(key) or {}).get('status') == 'protected-input'])
            signature = work_signature(shared)
            def wait_for_change(state):
                if state.get('requestId') != request:
                    return state
                return dict(state,phase='waiting',reason=reason,signature=signature,pids=pids)
            update_state(state_path(shared), wait_for_change)
        final = observe(shared)
        receipt = maintenance.metadata(shared)/'pressure-maintenance-latest.json'
        report.update(requestId=request, pressure=final)
        maintenance.write_json(receipt, report)
        return dict(final,handledRequestId=request,receipt=str(receipt))

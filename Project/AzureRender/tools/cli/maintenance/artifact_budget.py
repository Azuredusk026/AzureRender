"""Check the filesystem reserve and record expected task output (bytes)."""
import argparse
import json
from pathlib import Path
import shutil
import sqlite3
import subprocess

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.maintenance"

GIB = 2**30
MIB = 2**20
DEFAULT_PLANNED_BYTES = 2 * GIB


def evaluate(*, total, free, used, planned, quota=None, diagnostic=False):
    if any(type(value) is not int or value < 0 for value in (total, free, used, planned)) or total == 0 or free > total:
        raise ValueError('Budget values must be nonnegative integer bytes with free <= total')
    reasons = []
    if quota is not None and (type(quota) is not int or quota < 0):
        raise ValueError('Explicit quota must be nonnegative integer bytes')
    if quota is not None and used + planned > quota:
        reasons.append('run-quota')
    if free < planned or free == 0:
        reasons.append('insufficient-space')
    return dict(allowed=not reasons, reasons=reasons, totalBytes=total, freeBytes=free,
                usedBytes=used, plannedBytes=planned, quotaBytes=quota,
                reserveBytes=0, diagnostic=diagnostic)


def check(build, *, run=None, planned=DEFAULT_PLANNED_BYTES, quota=None, diagnostic=False):
    from .artifact_cleanup import is_link
    build = Path(build).absolute()
    if is_link(build) or any(is_link(p) for p in build.parents):
        raise ValueError('Link in build path')
    used = 0
    if run is not None:
        run = Path(run).absolute()
        runs = build / 'runs'
        if run.parent != runs or is_link(runs) or is_link(run) or not run.is_dir():
            raise ValueError('Run must be a real direct child of build/runs')
        from .artifact_maintenance import measure
        used = measure(run)
    usage = shutil.disk_usage(build)
    result = evaluate(total=usage[0], free=usage[2], used=used, planned=planned,
                      quota=quota, diagnostic=diagnostic)
    from .artifact_pressure import observe, shared_build, WRITE_RESERVE
    from .artifact_activity import coordination
    if coordination(shared_build(build)):
        result['reserveBytes'] = WRITE_RESERVE
        if usage[2] - planned < WRITE_RESERVE:
            result['allowed'] = False
            result['reasons'].append('shared-development-reserve')
    try:
        result['pressure'] = observe(build, refresh=False, sampled_free=usage[2])
    except (OSError, ValueError, sqlite3.Error, subprocess.SubprocessError) as error:
        result['pressure'] = dict(phase='observation-error',reason=str(error))
    from .artifact_maintenance import pool_budget, reserve_write
    if run is not None and result['allowed']:
        pool = reserve_write(build, run, used, planned)
    else:
        pool = pool_budget(build, run=run, used=used, planned=planned)
    result['managedPool'] = pool
    if not pool['allowed']:
        result['allowed'] = False
        result['reasons'].extend(pool['reasons'])
    return result


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--build', type=Path, default=Path(__file__).resolve().parents[3]/'build')
    parser.add_argument('--run', type=Path)
    parser.add_argument('--planned-bytes', type=int, default=DEFAULT_PLANNED_BYTES)
    parser.add_argument('--diagnostic', action='store_true')
    args = parser.parse_args()
    try:
        result = check(args.build, run=args.run, planned=args.planned_bytes, diagnostic=args.diagnostic)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if result['allowed'] else 2


if __name__ == '__main__':
    raise SystemExit(main())

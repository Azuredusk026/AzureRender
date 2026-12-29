"""Compile the generated catalog within its production deadline and compare every binary."""
import engine_paths
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import hashlib
import json
import subprocess
import sys
import time

from artifact_maintenance import digest, real_path


def verify_copies(binaries, candidate, outputs):
    """Read-only phase. Keep all candidates until the entire catalog agrees."""
    def check(path):
        relative = path.relative_to(candidate)
        original = real_path(binaries / relative)
        if binaries not in original.parents or real_path(path) != path:
            raise ValueError(f"Unexpected shader output path: {relative}")
        sha256 = digest(path)
        if sha256 != digest(original):
            raise AssertionError(f"Different shader bytes: {relative}")
        return relative.as_posix(), dict(bytes=path.stat().st_size, sha256=sha256)

    with ThreadPoolExecutor(max_workers=4) as pool:
        copies = dict(pool.map(check, sorted(candidate.rglob('*.spv'))))
    if outputs != copies.keys():
        raise AssertionError(f"Shader output set differs: {sorted(outputs ^ copies.keys())}")
    return copies


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--config', type=Path, required=True)
    args = parser.parse_args()
    engine = engine_paths.ROOT
    config = args.config.resolve()
    descriptor = json.loads(config.read_bytes())
    binaries = real_path(config.parent / descriptor['binaryRoot'])
    if descriptor['completeCatalog'] is not True:
        raise ValueError("The reload descriptor must cover the complete runtime catalog")
    outputs = {entry['output'] for entry in descriptor['programs']}
    planned_bytes = sum((binaries / name).stat().st_size for name in outputs) + 64 * 1024 * 1024
    run = Path(subprocess.check_output([
        sys.executable, str(engine / 'tools/artifact_cleanup.py'), '--new-run', 'shader-catalog',
        '--planned-bytes', str(planned_bytes)
    ], cwd=engine, text=True).strip())
    command = [str(args.executable.resolve()), '--compile-catalog',
               str(config), str(run / 'work')]
    with (run / 'compiler.log').open('wb') as log:
        result = subprocess.run(command, cwd=engine, stdout=log, stderr=log, timeout=90)
    report = json.loads((run / 'work/result.json').read_bytes())
    report.update(command=command, exitCode=result.returncode,
                  executableSha256=hashlib.sha256(args.executable.read_bytes()).hexdigest(),
                  configSha256=hashlib.sha256(config.read_bytes()).hexdigest(),
                  plannedBytes=planned_bytes)
    (run / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(dict(run=str(run), **report)), flush=True)
    result.check_returncode()
    if report['status'] != 'passed' or not (
            report['byteExactPrograms'] == report['programs'] == len(descriptor['programs'])):
        raise AssertionError(report)
    candidate = real_path(run / 'work/1/binary')
    if real_path(run) not in candidate.parents:
        raise ValueError("Candidate must belong to the shader catalog run")
    start = time.monotonic()
    copies = verify_copies(binaries, candidate, outputs)
    report['verificationSeconds'] = time.monotonic() - start
    (run / 'binary-copy-sha256.json').write_text(json.dumps(copies, indent=2) + '\n', encoding='utf-8')
    for name in copies:
        (candidate / name).unlink()
    report.update(reclaimedBinaryCopies=len(copies), reclaimedBytes=sum(v['bytes'] for v in copies.values()))
    (run / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    subprocess.run([sys.executable, str(engine / 'tools/artifact_cleanup.py'),
                    '--finish', str(run)], cwd=engine, check=True)


if __name__ == '__main__':
    main()

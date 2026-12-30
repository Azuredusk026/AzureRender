"""Read the actual includes recorded by Ninja for selected CMake hosts."""
import re
import subprocess
from pathlib import Path


OBJECT = re.compile(r'(?:^|/)CMakeFiles/([^/]+)\.dir/.+\.(?:obj|o)$', re.IGNORECASE)


def compiled_headers(target_lines, dependency_lines, counts):
    """Require the complete active object set, ignoring retired build entries."""
    outputs = {}
    for line in target_lines:
        name = line.rpartition(': ')[0].replace('\\', '/')
        match = OBJECT.search(name)
        if match and match[1] in counts:
            outputs[name] = match[1]
    for host, expected in counts.items():
        actual = sum(name == host for name in outputs.values())
        if not expected or expected != actual:
            raise ValueError(f'Expected {expected} compiled objects for {host}, found {actual}')

    dependencies = {host: set() for host in counts}
    current = None
    remaining = 0
    for line in dependency_lines:
        if not line.strip() or not line[0].isspace():
            if remaining:
                raise ValueError(f'Incomplete compiler dependency record for {current}')
            current = None
            if not line.strip():
                continue
            path, _, status = line.partition(': #deps ')
            current = outputs.pop(path.replace('\\', '/'), None)
            if current:
                if '(VALID)' not in status:
                    raise ValueError(f'Missing or stale Ninja dependencies for {path}')
                remaining = int(status.partition(',')[0])
                if remaining <= 0:
                    raise ValueError(f'Empty compiler dependency record for {path}')
        elif current:
            remaining -= 1
            dependencies[current].add(line.strip().replace('\\', '/'))
    if remaining:
        raise ValueError(f'Incomplete compiler dependency record for {current}')
    if outputs:
        raise ValueError(f'No Ninja dependencies for {next(iter(outputs))}')
    return dependencies


def compiler_audit(ninja, source, build, counts, forbidden):
    def lines(*args):
        try:
            result = subprocess.run([str(ninja), '-t', *args], cwd=build, capture_output=True, timeout=30)
        except subprocess.TimeoutExpired as exc:
            raise ValueError('Timed out reading Ninja dependencies') from exc
        if result.returncode:
            raise ValueError(result.stderr.decode('utf-8', errors='replace') or 'Cannot read Ninja dependencies')
        return result.stdout.decode('utf-8').splitlines()

    headers = compiled_headers(lines('targets', 'all'), lines('deps'), counts)
    if 'AzureEditor' not in headers:
        raise ValueError('No compiled AzureEditor in this build')
    report, violations = {}, []
    paths = {}
    for host, entries in headers.items():
        local = set()
        for name in entries:
            if name not in paths:
                paths[name] = (build / Path(name)).resolve()
            path = paths[name]
            if path.is_relative_to(source / 'src'):
                local.add(path)
        if not local:
            raise ValueError(f'No first-party compiler dependencies for {host}')
        report[host] = {'objects': counts[host], 'localFiles': len(local)}
        for path in sorted(local):
            if forbidden(host, path):
                violations.append({'kind':'compiled-include', 'from':host, 'file':str(path.relative_to(source))})
    return report, violations

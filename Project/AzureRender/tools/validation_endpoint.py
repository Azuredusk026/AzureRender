"""Wait for an owned process to publish its complete local validation endpoint."""
import json
import os
import socket
import time


def exchange(endpoint, token, request, *, io_timeout=None):
    request = dict(request, schemaVersion=1, token=token)
    with socket.create_connection((endpoint['address'], endpoint['port']), timeout=3) as client:
        client.settimeout(io_timeout if io_timeout is not None else max(3, min(62, request.get('timeoutMs', 10000) / 1000 + 2)))
        client.sendall((json.dumps(request) + '\n').encode())
        with client.makefile('rb') as stream:
            line = stream.readline(1024 * 1024 + 1)
    if len(line) > 1024 * 1024:
        raise ValueError("Validation response exceeded one MiB")
    return json.loads(line)


def wait_for_endpoint(path, process, timeout, *, previous=None):
    deadline = time.monotonic() + timeout
    while True:
        if process.poll() is not None:
            raise RuntimeError(f"Host exited before publishing {path} (exit {process.returncode})")
        error = None
        try:
            if previous is None:
                return json.loads(path.read_text(encoding="utf-8"))
            current = path.stat()
            # Poll metadata while the previous file is visible. A CRT reader of the
            # old destination would prevent the publisher from replacing it on Windows.
            if (not os.path.samestat(current, previous) or current.st_size != previous.st_size
                    or current.st_mtime_ns != previous.st_mtime_ns):
                return json.loads(path.read_text(encoding="utf-8"))
        except (FileNotFoundError, PermissionError) as exc:
            if isinstance(exc, PermissionError) and os.name != "nt":
                raise
            error = exc
        if time.monotonic() >= deadline:
            raise TimeoutError(f"Timed out reading published endpoint {path}") from error
        time.sleep(.02)

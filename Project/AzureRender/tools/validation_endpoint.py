"""Wait for an owned process to publish its complete local validation endpoint."""
import json
import os
import time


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

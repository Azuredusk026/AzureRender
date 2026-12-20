"""Run independent capture jobs in a bounded window and yield results in input order."""
import os
from collections import deque
from concurrent.futures import ThreadPoolExecutor


def ordered_captures(jobs, capture, workers=1):
    """Keep validation and shared reports in the caller. Each job owns its output."""
    if type(workers) is not int or not 1 <= workers <= 5:
        raise ValueError("Capture workers must be between 1 and 5")
    # The shared desktop reserves one GPU slot for the entire process tree.
    if workers == 1 or os.environ.get('AZURE_DISPATCH_SERIAL') == '1':
        yield from map(capture, jobs)
        return
    jobs = iter(jobs)
    pending = deque()
    with ThreadPoolExecutor(max_workers=workers) as pool:
        try:
            for _ in range(workers):
                try:
                    pending.append(pool.submit(capture, next(jobs)))
                except StopIteration:
                    break
            while pending:
                yield pending.popleft().result()
                try:
                    pending.append(pool.submit(capture, next(jobs)))
                except StopIteration:
                    pass
        finally:
            for future in pending:
                future.cancel()

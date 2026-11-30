"""Exercise the production TCP transport with a minimal host."""
import argparse
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from validation_endpoint import wait_for_endpoint


def exchange(endpoint, token, request, *, io_timeout=None):
    request = dict(request, schemaVersion=1, token=token)
    with socket.create_connection((endpoint['address'], endpoint['port']), timeout=3) as client:
        client.settimeout(io_timeout if io_timeout is not None else max(3, min(62, request.get('timeoutMs', 10000) / 1000 + 2)))
        client.sendall((json.dumps(request) + '\n').encode())
        with client.makefile('rb') as stream:
            line = stream.readline(1024 * 1024 + 1)
    assert len(line) <= 1024 * 1024
    return json.loads(line)


def check_windows_publication():
    if os.name != 'nt':
        return
    from unittest.mock import Mock

    endpoint = {"schemaVersion": 1, "address": "127.0.0.1", "port": 12345}
    path = Mock(spec=Path)
    path.read_text.side_effect = [PermissionError("Sharing violation"), json.dumps(endpoint)]
    process = Mock(spec=subprocess.Popen)
    process.poll.return_value = None
    assert wait_for_endpoint(path, process, 1) == endpoint
    assert path.read_text.call_count == 2

    previous = Mock(st_dev=1, st_ino=1, st_size=64, st_mtime_ns=10)
    replaced = Mock(st_dev=1, st_ino=2, st_size=64, st_mtime_ns=10)
    path = Mock(spec=Path)
    path.stat.side_effect = [previous, replaced]
    path.read_text.return_value = json.dumps(endpoint)
    assert wait_for_endpoint(path, process, 1, previous=previous) == endpoint
    assert path.stat.call_count == 2 and path.read_text.call_count == 1


def main(probe):
    check_windows_publication()
    env = dict(os.environ, AZURE_VALIDATION_TEST_TOKEN='protocol-test-token')
    with tempfile.TemporaryDirectory(prefix='azure protocol ') as directory:
        endpoint_file = Path(directory) / 'endpoint.json'
        stale = {"schemaVersion": 1, "address": "127.0.0.1", "port": 0}
        endpoint_file.write_text(json.dumps(stale))
        previous_file = endpoint_file.stat()
        process = subprocess.Popen([str(probe), str(endpoint_file), '127.0.0.1'], env=env,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            endpoint = wait_for_endpoint(endpoint_file, process, 10, previous=previous_file)
            assert endpoint['schemaVersion'] == 1 and endpoint['port'] > 0
            assert set(endpoint) == {'schemaVersion', 'address', 'port'}
            token = env['AZURE_VALIDATION_TEST_TOKEN']
            assert exchange(endpoint, 'invalid', dict(op='query', name='engine.status'))['code'] == 'Unauthorized'
            assert exchange(endpoint, token, dict(op='describe'))['passed']
            assert exchange(endpoint, token, dict(op='query', name='engine.status'))['value'] == 'running'
            assert not exchange(endpoint, token, dict(op='query', name='missing'))['passed']
            assert not exchange(endpoint, token, dict(op='unknown'))['passed']
            assert exchange(endpoint, token, dict(op='wait-until', name='engine.status', equals='missing', timeoutMs=1))['code'] == 'Timeout'
            assert not exchange(endpoint, token, dict(op='assert', name='engine.status', equals='missing'))['passed']
            assert exchange(endpoint, token, dict(op='wait-frames', frames=2))['passed']
            with ThreadPoolExecutor(max_workers=1) as pool:
                pending = pool.submit(exchange, endpoint, token, dict(op='wait-until', name='engine.status', equals='missing', timeoutMs=1000))
                time.sleep(.1)
                start = time.monotonic()
                assert exchange(endpoint, token, dict(op='query', name='engine.status'))['passed']
                assert time.monotonic() - start < .5, 'Pending wait blocks independent control query'
                assert pending.result()['code'] == 'Timeout'
            with socket.create_connection((endpoint['address'], endpoint['port']), timeout=3) as client:
                client.sendall(b'{' + b'x' * 65536)
                assert json.loads(client.makefile('rb').readline())['code'] == 'RequestTooLarge'
            assert exchange(endpoint, token, dict(op='edit'))['passed']
            assert process.wait(timeout=5) == 0
        finally:
            if process.poll() is None:
                process.kill()
            process.communicate()
        for address, secret in [('0.0.0.0', token), ('192.0.2.1', token), ('127.0.0.1', '')]:
            env['AZURE_VALIDATION_TEST_TOKEN'] = secret
            result = subprocess.run([str(probe), str(endpoint_file), address], env=env, capture_output=True, timeout=5)
            assert result.returncode != 0, (address, secret)
    print('Validation transport: discovery, authentication, limits, timeout and shutdown passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--probe', type=Path, default=Path('build/ninja-msvc-debug/AzureValidationProbe.exe'))
    main(parser.parse_args().probe.resolve())

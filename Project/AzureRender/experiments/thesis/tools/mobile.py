"""F07 ARM64 deployment and Vulkan smoke test. Uses an explicitly selected ADB target."""
import argparse
from contextlib import closing
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import secrets
import subprocess
import time

from qualification import evaluate


SHADERS = ('geometry.vert', 'geometry.frag', 'mesh.vert', 'mesh.frag', 'fullscreen.vert',
           'toon.frag', 'toon-local.frag', 'toon-dynamic.frag', 'contour.frag')
PAYLOAD = ('qualification', 'benchmark', 'scenes/helmet.scene',
           *(f'shaders/{name}.spv' for name in SHADERS))


def qualify(device):
    """Reject historical sphere-only qualifications and unsupported paths with reasons."""
    result = evaluate(device)
    reasons = result['reasons'].copy()
    if not result['drlr']:
        reasons.append('DRLR feature, extension/core support or input attachments unavailable')
    if device.get('localReadDeviceCreationResult') != 0:
        reasons.append(f"DRLR device creation: {device.get('localReadDeviceCreationResult')}")
    formats = {f['name']: f for f in device['formats']}
    for name, fmt, usage in [('albedo', 37, 148), ('normalDepth', 97, 148), ('depth', 126, 32),
                             ('toon', 37, 21), ('output', 37, 17), ('texture', 43, 6)]:
        f = formats.get(name, {})
        if (f.get('format'), f.get('usage')) != (fmt, usage):
            reasons.append(f'{name}: Vulkan format/usage mismatch')
    tex = formats.get('texture', {})
    if not (tex.get('supported') and tex.get('sampleCounts', 0) & 1 and tex.get('layers', 0) >= 5
            and min(tex.get('maxWidth', 0), tex.get('maxHeight', 0)) >= 1024):
        reasons.append('texture: five 1024x1024 single-sample sRGB layers required')
    if reasons:
        raise RuntimeError('; '.join(reasons))


def environment(battery, thermal, frequency):
    """Battery temperature is a boundary observation, not a GPU sensor."""
    connections = dict(re.findall(r'(AC|USB|Wireless|Dock) powered:\s*(true|false)', battery))
    temperature = re.search(r'\btemperature:\s*(-?\d+)', battery)
    status = re.search(r'Thermal Status:\s*(\d+)', thermal)
    if not (temperature and status and {'AC', 'USB', 'Wireless'} <= connections.keys()):
        raise RuntimeError('Android battery or thermal status unavailable')
    active = sorted(key for key, state in connections.items() if state == 'true')
    match = re.fullmatch(r'(\S+) (\d+)', frequency.strip())
    return dict(utc=datetime.now(timezone.utc).isoformat(), thermal=int(status[1]),
                power='+'.join(active) or 'Battery', temperature=int(temperature[1])/10,
                temperatureSource='dumpsys battery (C)', clock=int(match[2])/1e6 if match else None,
                clockSource=match[1] if match else 'GPU devfreq cur_freq inaccessible')


class Mobile:
    def __init__(self, serial, build):
        if not serial:
            raise ValueError('ADB serial required')
        self.serial, self.build = serial, Path(build)
        self.remote = '/data/local/tmp/azr-thesis-' + secrets.token_hex(8)
        self.device = None
        self.owned = self.ready = False

    def adb(self, *args):
        result = subprocess.run(['adb', '-s', self.serial, *args], capture_output=True,
                                text=True, encoding='utf8', errors='replace', timeout=180)
        if result.returncode:
            raise RuntimeError(f'adb {args[0]}: {result.stderr.strip()} {result.stdout.strip()}')
        return result.stdout.strip()

    def shell(self, cmd):
        return self.adb('shell', cmd)

    def prepare(self):
        if self.owned:
            raise RuntimeError('already deployed')
        if self.adb('get-state') != 'device':
            raise RuntimeError('ADB device not authorized or offline')
        if ('arm64-v8a' not in self.shell('getprop ro.product.cpu.abilist').split(',')
                or int(self.shell('getprop ro.build.version.sdk')) < 35):
            raise RuntimeError('ARM64 Android API 35 or later required')
        hashes = {key: hashlib.sha256((self.build/key).read_bytes()).hexdigest() for key in PAYLOAD}
        manifest = json.loads((self.build/'scenes/helmet.json').read_bytes())
        if manifest['sha256'] != hashes['scenes/helmet.scene'] or manifest['model'] != 'FlightHelmet':
            raise RuntimeError('FlightHelmet scene digest or model mismatch')
        d = self.remote
        self.shell(f'mkdir {d}')
        self.owned = True
        self.shell(f'mkdir {d}/scenes {d}/shaders')
        for key in PAYLOAD:
            self.adb('push', str(self.build/key), f'{d}/{key}')
        actual = self.shell(f'cd {d} && sha256sum ' + ' '.join(PAYLOAD))
        if {name: digest for digest, name in map(str.split, actual.splitlines())} != hashes:
            raise RuntimeError('deployed payload digest mismatch')
        self.shell(f'cd {d} && chmod 700 qualification benchmark && '
                   './qualification cap.json --attempt-local-read')
        cap = json.loads(self.shell(f'cat {d}/cap.json'))
        mali = [gpu for gpu in cap['devices'] if 'Mali' in gpu['name']]
        if len(mali) != 1:
            raise RuntimeError('expected exactly one Mali GPU')
        self.device = mali[0]
        self.device.update(androidModel=self.shell('getprop ro.product.model'),
                           androidBuild=self.shell('getprop ro.build.id'))
        qualify(self.device)
        self.ready = True
        return self.device

    def env(self):
        if not self.ready:
            raise RuntimeError('device not qualified')
        reading = environment(self.shell('dumpsys battery'), self.shell('dumpsys thermalservice'),
                              self.shell('for f in /sys/class/devfreq/*mali*/cur_freq '
                                         '/sys/class/devfreq/*gpu*/cur_freq; do '
                                         'v=$(cat "$f" 2>/dev/null) && { echo "$f $v"; break; }; '
                                         'done; true'))
        return dict(device=self.device['name'], **reading)

    def run(self, path, group, width, height, warmup, frames, output):
        if not self.ready:
            raise RuntimeError('device not qualified')
        if (path not in ('traditional', 'subpasses', 'drlr') or group not in ('A', 'B', 'C', 'D')
                or (path == 'traditional' and group in ('B', 'D'))
                or not all(type(n) is int for n in (width, height, warmup, frames))
                or not (1 <= width <= 2560 and 1 <= height <= 1440
                        and 0 <= warmup <= 1000000 and 1 <= frames <= 1000000)):
            raise ValueError('unsupported mobile workload')
        output = Path(output)
        output.mkdir(parents=True, exist_ok=True)
        files = ('run.json', 'image.rgba')
        if any((output/name).exists() for name in files):
            raise FileExistsError(output)
        d = self.remote
        self.shell(f'cd {d} && mkdir result && ./benchmark --gpu Mali --scene scenes/helmet.scene '
                   f'--shaders shaders --output result --path {path} --group {group} '
                   f'--width {width} --height {height} --warmup {warmup} --frames {frames}')
        for name in files:
            self.adb('pull', f'{d}/result/{name}', str(output/name))
        self.shell(f'cd {d} && rm result/run.json result/image.rgba result/image.ppm && rmdir result')

    def close(self):
        if self.owned:
            self.shell(f'cd {self.remote} && rm -f cap.json result/run.json result/image.rgba '
                       'result/image.ppm ' + ' '.join(PAYLOAD) +
                       ' && { if [ -d result ]; then rmdir result; fi; } '
                       f'&& rmdir scenes shaders && cd .. && rmdir {self.remote}')
            self.owned = self.ready = False


def smoke(host, output):
    from study import PATHS, checked, measure, save
    (output/'raw').mkdir(parents=True)
    report = dict(status='pending', runs=[])
    try:
        with closing(host):
            device = host.prepare()
            start = time.time()
            for path in PATHS:
                row = measure(host, output, [path, 'C', 1920, 1080], path, start, 30, 60)
                report['runs'].append(row)
                checked(output, row, device, 30, 60)
                if row['image'] != report['runs'][0]['image']:
                    raise RuntimeError(f'{path}: image digest mismatch')
            report['status'] = 'visual-only'
    except Exception as exc:
        report.update(status='failed', reason=str(exc))
        raise
    finally:
        save(output/'smoke.json', dict(device=host.device, **report))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    smoke(Mobile(args.serial, args.build), args.output)

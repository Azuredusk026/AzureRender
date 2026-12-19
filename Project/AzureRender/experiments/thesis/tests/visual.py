"""Run real GPU equivalence checks in a fresh directory (requires numpy, Pillow)."""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

PATHS = ['traditional', 'subpasses', 'drlr']


def verify(build, root, scene, pose):
    root.mkdir(parents=True)
    results = {}
    for group in ('A', 'C') if scene else ('C',):
        images = []
        for path in PATHS:
            target = root / (group + '-' + path)
            cmd = [build / 'AzureThesisBenchmark', '--shaders', build / 'shaders',
                   '--validation', '--warmup', '3', '--frames', '12', '--group', group,
                   '--pose', str(pose), '--path', path, '--output', target]
            if scene:
                cmd.extend(['--scene', build / 'scenes' / (scene + '.scene')])
            subprocess.run(cmd, check=True, timeout=60)
            raw = json.loads((target / 'run.json').read_bytes())
            data = (target / 'image.rgba').read_bytes()
            assert raw['validationErrors'] == 0 and min(raw['gpuMs']) > 0
            assert raw['geometryDraws'] == 15 * (5 if scene == 'helmet' else 1)
            assert raw['triangles'] == {'helmet': 93986, 'fox': 576, '': 960}[scene]
            assert raw['toonDraws'] == 15 and raw['contourDraws'] == 15 * (group == 'C')
            assert raw['nextSubpassCalls'] == 15 * (path == 'subpasses')
            assert raw['beginRenderingCalls'] == 15 * (path == 'drlr')
            img = np.frombuffer(data, np.uint8).reshape(1080, 1920, 4)
            assert img[:, :, 0].max() > img[:, :, 0].min()
            images.append(img)
            Image.fromarray(img).save(target.with_suffix('.png'))
        diff = np.ptp(images, axis=0).max(axis=2)
        Image.fromarray(diff).save(root / (group + '-diff.png'))
        results[group] = dict(maxChannel=int(diff.max()), pixels=int(np.count_nonzero(diff)),
                              sha256=hashlib.sha256(data).hexdigest())
        assert not diff.any(), results
    if scene:
        assert results['A'] != results['C']
        for view in range(1, 5):
            subprocess.run(cmd + ['--view', str(view), '--output', root / str(view)], check=True)
            Image.open(root / str(view) / 'image.ppm').save(root / f'view{view}.png')
    (root / 'visual.json').write_text(json.dumps(results, indent=2))
    print(results)


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Enable assertions')
    parser = argparse.ArgumentParser()
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--scene', default='')
    parser.add_argument('--pose', type=int, default=0)
    a = parser.parse_args()
    verify(a.build, a.output, a.scene, a.pose)

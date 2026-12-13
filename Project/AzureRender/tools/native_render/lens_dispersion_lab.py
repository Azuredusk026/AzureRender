"""Exercise lens dispersion on a synthetic, asset-free HDR scene."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import ImageChops

from native_render.irradiance_view_lab import capture, fixture


def run(player, output):
    output.mkdir(parents=True)
    project = output / 'project'
    fixture(project, 'sky')
    path = project / 'level.azurelevel'
    level = json.loads(path.read_bytes())
    settings = level['renderSettings']
    # No neighbouring display filter: an unchanged red ray must be bit-exact.
    settings.update(antiAliasing=0, saturation=1, contrast=1, bloomEnabled=False)
    images, hashes = {}, {}
    offsets = {'zero': [0, 0], 'jitterX': [.5, 0], 'jitterY': [0, -.5],
               'combined': [-.375, 1/18], 'diagnostic': [.5, -.5]}
    for key, lens, view in [
            ('default', None, 'beauty'), ('zero', [0, 0], 'beauty'),
            ('green', [.04, 0], 'beauty'), ('blue', [0, -.04], 'beauty'),
            ('jitterX', [0, 0], 'beauty'), ('jitterY', [0, 0], 'beauty'),
            ('combined', [.004, .006], 'beauty'),
            ('diagnostic', [.04, -.04], 'albedo'), ('control', [0, 0], 'albedo')]:
        settings.pop('sourceJitterPixels', None)
        if key in offsets:
            settings['sourceJitterPixels'] = offsets[key]
        if lens is not None:
            settings['lensDispersion'] = lens
        path.write_text(json.dumps(level), encoding='utf-8')
        images[key] = capture(player, project, output / key, view)
        manifest = json.loads((output / key / 'frames/capture_manifest.json').read_bytes())
        hashes[key] = manifest['qaStateHash']
        effective = lens if lens and view == 'beauty' else [0, 0]
        actual = manifest['gradeSettings']['lensDispersion']
        if max(abs(x-y) for x, y in zip(effective, actual, strict=True)) > 1e-6:
            raise AssertionError((key, actual, effective))
        expected = offsets.get(key, [0, 0]) if view == 'beauty' else [0, 0]
        jitter = manifest['gradeSettings']['sourceJitterPixels']
        if max(abs(x-y) for x, y in zip(expected, jitter, strict=True)) > 1e-6:
            raise AssertionError((key, jitter, expected))

    def delta(a, b):
        return [v for _, v in ImageChops.difference(images[a], images[b]).getextrema()]

    changes = {key: delta(key, 'default') for key in ('zero', 'green', 'blue', 'jitterX', 'jitterY', 'combined')}
    changes['diagnostic'] = delta('diagnostic', 'control')
    if any(changes['zero'] + changes['diagnostic']) or hashes['zero'] != hashes['default']:
        raise AssertionError(('Neutral or diagnostic path changed', changes, hashes))
    for key, channel in [('green', 1), ('blue', 2)]:
        if [i for i, v in enumerate(changes[key]) if v] != [channel] or hashes[key] == hashes['default']:
            raise AssertionError(('Channel isolation', changes, hashes))
    if len({hashes[k] for k in ('default', 'jitterX', 'jitterY', 'combined')}) != 4:
        raise AssertionError(('Jitter state', hashes))
    # The display curve is monotonic. Each result must lie between the sampled
    # neighbours, including the repeated centre at the clamped boundary.
    centre = np.asarray(images['default'], dtype=np.int16)
    for key, axis, step in [('jitterX', 1, 1), ('jitterY', 0, -1)]:
        indices = np.arange(centre.shape[axis]) + step
        adjacent = np.take(centre, indices, axis=axis, mode='clip')
        actual = np.asarray(images[key], dtype=np.int16)
        edge = -1 if step > 0 else 0
        if (not all(changes[key]) or np.any(actual < np.minimum(centre, adjacent))
                or np.any(actual > np.maximum(centre, adjacent))
                or not np.array_equal(actual.take(edge, axis=axis), centre.take(edge, axis=axis))):
            raise AssertionError(('Jitter direction or boundary', key, changes))
    (output / 'check.json').write_text(json.dumps(dict(maxCodeDelta=changes, states=hashes), indent=2))
    print(changes)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    run(args.player.resolve(), args.output.resolve())

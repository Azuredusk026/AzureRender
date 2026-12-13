"""Exercise lens dispersion on a synthetic, asset-free HDR scene."""
import argparse
import json
from pathlib import Path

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
    for key, lens, view in [
            ('default', None, 'beauty'), ('zero', [0, 0], 'beauty'),
            ('green', [.04, 0], 'beauty'), ('blue', [0, -.04], 'beauty'),
            ('diagnostic', [.04, -.04], 'albedo'), ('control', [0, 0], 'albedo')]:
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

    def delta(a, b):
        return [v for _, v in ImageChops.difference(images[a], images[b]).getextrema()]

    changes = {key: delta(key, 'default') for key in ('zero', 'green', 'blue')}
    changes['diagnostic'] = delta('diagnostic', 'control')
    if any(changes['zero'] + changes['diagnostic']) or hashes['zero'] != hashes['default']:
        raise AssertionError(('Neutral or diagnostic path changed', changes, hashes))
    for key, channel in [('green', 1), ('blue', 2)]:
        if [i for i, v in enumerate(changes[key]) if v] != [channel] or hashes[key] == hashes['default']:
            raise AssertionError(('Channel isolation', changes, hashes))
    (output / 'check.json').write_text(json.dumps(dict(maxCodeDelta=changes, states=hashes), indent=2))
    print(changes)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    run(args.player.resolve(), args.output.resolve())

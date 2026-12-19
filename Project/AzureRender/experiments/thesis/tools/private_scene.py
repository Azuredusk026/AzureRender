"""Convert the local static character for private QA only. Never include in delivery."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import struct

import numpy as np

from scene_pack import primitive, write_scene

ENGINE = Path(__file__).resolve().parents[3]
SOURCE = ENGINE/'assets_private/laevat_static/laevat_static_textured.glb'
CENTER = (0., 1.21, .045)
SCALE = 4.25
SIDE = 1024


def unpack(blob):
    magic, version, size, length, tag = struct.unpack_from('<4sIII4s', blob)
    if (magic, version, size, tag) != (b'glTF', 2, len(blob), b'JSON'):
        raise ValueError('invalid binary glTF 2.0 header')
    end = 20 + length
    size, tag = struct.unpack_from('<I4s', blob, end)
    if tag != b'BIN\0' or end + 8 + size != len(blob):
        raise ValueError('expected one embedded binary buffer')
    gltf = json.loads(blob[20:end])
    if gltf['nodes'] != [{'mesh': 0}] or len(gltf['meshes']) != 1:
        raise ValueError('expected the untransformed static mesh')
    data = memoryview(blob)[end+8:]
    images = {}
    for image in gltf['images']:
        view = gltf['bufferViews'][image['bufferView']]
        start = view.get('byteOffset', 0)
        if view['buffer'] or start < 0 or start + view['byteLength'] > len(data):
            raise ValueError('invalid embedded texture range')
        name = image['name']
        if name in images:
            raise ValueError('duplicate embedded texture name')
        image['uri'] = name
        images[name] = data[start:start+view['byteLength']]
    return gltf, data, images


def convert(run):
    run = run.resolve(strict=True)
    local = (run/'local').resolve()
    if (run.parent != (ENGINE/'build/runs').resolve() or not (run/'budget.json').is_file()
            or local.parent != run or local.name != 'local'):
        raise ValueError('expected a managed task with a local-only output directory')
    for name in ('private.scene', 'private.json'):
        if (local/name).exists() or (local/name).is_symlink():
            raise FileExistsError(local/name)
    source = SOURCE.read_bytes()
    digest = sha256(source).hexdigest()
    gltf, data, images = unpack(source)
    vertices, indices, textures, batches = [], [], [], []
    base = 0
    for p in gltf['meshes'][0]['primitives']:
        material = gltf['materials'][p['material']]
        if material['name'] in ('M_hairshadow_common_01_001', 'M_eyeshadow_common_01'):
            continue
        # Turntable yaw preserves Y. Reject only whole batches below the view.
        if gltf['accessors'][p['attributes']['POSITION']]['max'][1] < CENTER[1] - 1/(.92*SCALE):
            continue
        mesh = dict(name=material['name'], primitives=[p])
        v, i, texture, batch = primitive(gltf, data, mesh, len(batches), images.__getitem__, SIDE)
        v[:, :3] = (v[:, :3] - CENTER) * SCALE
        vertices.append(v)
        indices.append(i + base)
        base += len(v)
        textures.append(texture)
        batches.append(batch)
    if len(batches) != 7:
        raise ValueError('unexpected portrait batch count')
    metadata = dict(model='Laevat', inputs={SOURCE.name: digest}, license='local QA only',
                    changes='Static portrait, opaque base color, no shadow cards or hull',
                    portrait=dict(centerMeters=CENTER, scale=SCALE), distributable=False,
                    timingQualified=False, animation=None, frame=0, stepSeconds=0)
    write_scene(local/'private.scene', [np.concatenate(vertices)], indices, textures, SIDE, batches,
                metadata, normalize=False, revision=digest, source=SOURCE.relative_to(ENGINE).as_posix())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    convert(parser.parse_args().run)

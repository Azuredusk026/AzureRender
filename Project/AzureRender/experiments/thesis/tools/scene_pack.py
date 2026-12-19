"""Build only the pinned public thesis samples. No network at runtime."""
import argparse
from hashlib import sha256
import io
import json
from pathlib import Path
import struct
import subprocess

import numpy as np
from PIL import Image, __version__ as PIL_VERSION

REV = '6927e3f720516e33929f0361d564a2c075f4b3d2'
REPO = 'KhronosGroup/glTF-Sample-Assets'
HELMET = {
    'LICENSE.md': 'dae9c3cacb2b7ea8289b3f32f2d38560d39070d3848288aa1f6f94140023f7ba',
    'glTF/FlightHelmet.gltf': 'c9c16c8b85749f62f38ec6069700e5388c6894d8e566f51a35cc270255402cd3',
    'glTF/FlightHelmet.bin': '9e623a27f837e1cc995d1380da5fd3becf4d29586fefba882fc0ba76b49f94bf',
    'glTF/FlightHelmet_Materials_GlassPlasticMat_BaseColor.png':
        '0914544aabe161046f417274051e34ecc85163cfce6698581b3e1e18c96fe4f1',
    'glTF/FlightHelmet_Materials_LeatherPartsMat_BaseColor.png':
        'c9346ac6daa3ad34d0b36c1e7cf311ccbcc298710ea453cdf3b6ad40dc60013f',
    'glTF/FlightHelmet_Materials_RubberWoodMat_BaseColor.png':
        'f751d643d1f220b300705d9ad57ed284a883eb7d3788469199b752f4381dcc37',
    'glTF/FlightHelmet_Materials_MetalPartsMat_BaseColor.png':
        '8e26add3ad1b2398d58638580bb1fe56f2fbae3572b4a682b6595a5a26fb1b40',
}


def read_input(root, model, hashes, name, fetch=False):
    expected = hashes[name]
    path = root / model / name
    if not path.exists() and fetch:
        path.parent.mkdir(parents=True, exist_ok=True)
        url = f'https://api.github.com/repos/{REPO}/contents/Models/{model}/{name}?ref={REV}'
        partial = path.with_suffix(path.suffix + '.part')
        for _ in range(5):
            result = subprocess.run([
                'curl', '-fsSL', '--max-time', '300', '-C', '-', '-o', str(partial),
                '-H', 'Accept: application/vnd.github.raw+json', url], check=False)
            if partial.is_file() and sha256(partial.read_bytes()).hexdigest() == expected:
                partial.replace(path)
                break
            if result.returncode not in (18, 28, 56):
                raise ValueError(f'{name}: download failed or SHA-256 mismatch, check {partial}')
        else:
            raise ValueError(f'{name}: interrupted download, retry --download')
    data = path.read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f'{path}: SHA-256 mismatch')
    return data


def accessor(gltf, data, i):
    # The pinned glTF input uses tightly packed little-endian accessors.
    a = gltf['accessors'][i]
    view = gltf['bufferViews'][a['bufferView']]
    n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
    dtype = {5121: 'u1', 5123: '<u2', 5125: '<u4', 5126: '<f4'}[a['componentType']]
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    if 'sparse' in a or view.get('byteStride', n * np.dtype(dtype).itemsize) != n * np.dtype(dtype).itemsize:
        raise ValueError(f'accessor {i}: sparse or interleaved')
    return np.frombuffer(data, dtype=dtype, count=a['count'] * n, offset=start).reshape(-1, n)


def unit(normals):
    length = np.linalg.norm(normals, axis=-1, keepdims=True)
    if np.any(length < 1e-7):
        raise ValueError('degenerate NORMAL')
    return normals / length


def primitive(gltf, data, mesh, layer, texture, side):
    name = mesh['name']
    p, = mesh['primitives']
    attrs = p['attributes']
    for field in ('POSITION', 'NORMAL', 'TEXCOORD_0'):
        if field not in attrs:
            raise ValueError(f'{name}: missing {field}')
    try:
        pos, normal, uv = (accessor(gltf, data, attrs[k]) for k in ('POSITION', 'NORMAL', 'TEXCOORD_0'))
        indices = accessor(gltf, data, p['indices']).astype('<u4').ravel()
        if len(indices) % 3 or indices.max() >= len(pos) or p.get('mode', 4) != 4:
            raise ValueError('invalid triangle indices')
        material = gltf['materials'][p['material']]
        index = material['pbrMetallicRoughness']['baseColorTexture']['index']
        uri = gltf['images'][gltf['textures'][index]['source']]['uri']
        with Image.open(io.BytesIO(texture(uri))) as image:
            pixels = image.convert('RGB').resize((side, side), Image.Resampling.LANCZOS).convert('RGBA')
        vertices = np.column_stack((pos, unit(normal), uv, np.full(len(pos), layer, dtype='<f4')))
        batch = dict(mesh=name, material=material['name'], materialIndex=p['material'],
                     layer=layer, baseColor=uri, triangles=len(indices) // 3)
        return vertices, indices, pixels.tobytes(), batch
    except (ValueError, OSError, KeyError, IndexError) as exc:
        raise ValueError(f'{name}: glTF primitive or baseColorTexture: {exc}') from exc


def write_scene(path, frames, indices, textures, side, batches, manifest):
    frames = np.array(frames, dtype='<f4', copy=True)
    if frames.shape[2] != 9 or not np.isfinite(frames).all():
        raise ValueError('invalid vertex data')
    # One transform for the entire clip keeps animation and comparison cameras stable.
    pos = frames[:, :, :3]
    lo, hi = pos.min(axis=(0, 1)), pos.max(axis=(0, 1))
    pos -= (lo + hi) * 0.5
    pos *= 2.0 / float(max(hi - lo))
    counts = [len(x) for x in indices]
    header = struct.pack('<8I', 0x31505946, 1, len(frames), frames.shape[1],
                         sum(counts), len(batches), side, 0)
    blob = b''.join([header, np.asarray(counts, dtype='<u4').tobytes(),
                     np.concatenate(indices).astype('<u4').tobytes(), *textures, frames.tobytes()])
    digest = sha256(blob).hexdigest()
    manifest.update(schema=1, sceneId=f'{path.stem}-{digest[:16]}', sha256=digest, revision=REV,
                    source=f'https://github.com/{REPO}/tree/{REV}/Models/{manifest["model"]}',
                    generator=dict(version=1, numpy=np.__version__, pillow=PIL_VERSION),
                    batches=batches, triangles=sum(counts) // 3, vertices=frames.shape[1],
                    frameCount=len(frames), textureSide=side, textureFormat='RGBA8 sRGB opaque',
                    camera=dict(projection='orthographic +Z, Y up', scale=0.92, yawRadians=0,
                                depthOffset=0.5, depthScale=-0.29),
                    light=dict(direction=[-0.54, 0.74, 0.51], thresholds=[0.12, 0.60],
                               bands=[0.68, 0.94, 1.18]),
                    contour=dict(neighbors=4, depthThreshold=0.02, normalThreshold=0.35))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(blob)
    path.with_suffix('.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print(f'{path}: {digest}')


def helmet(root, output, fetch):
    def read(name):
        return read_input(root, 'FlightHelmet', HELMET, name, fetch)

    read('LICENSE.md')
    gltf = json.loads(read('glTF/FlightHelmet.gltf'))
    data = read('glTF/FlightHelmet.bin')
    vertices, indices, textures, batches = [], [], [], []
    base = 0
    for mesh in gltf['meshes']:
        p, = mesh['primitives']
        if 'KHR_materials_transmission' in gltf['materials'][p['material']].get('extensions', {}):
            continue
        v, i, pixels, batch = primitive(gltf, data, mesh, len(batches), lambda uri: read('glTF/' + uri), 1024)
        vertices.append(v)
        indices.append(i + base)
        base += len(v)
        textures.append(pixels)
        batches.append(batch)
    if len(batches) != 5 or sum(map(len, indices)) != 93986 * 3:
        raise ValueError('FlightHelmet: expected 5 opaque batches and 93,986 triangles')
    write_scene(output / 'helmet.scene', [np.concatenate(vertices)], indices, textures, 1024, batches,
                dict(model='FlightHelmet', inputs=HELMET, license='CC0-1.0', credit='Gary Hsu (conversion)',
                     changes='Excluded transmissive Lenses_low, centered and uniformly scaled, resized base color.',
                     animation=None, frame=0, stepSeconds=0))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--download', action='store_true', help='Fetch missing source files from GitHub')
    args = parser.parse_args()
    helmet(args.assets, args.output, args.download)

"""Bind a PNG with straight alpha to a selected unlit card material in a GLB."""
import argparse
import base64
from io import BytesIO
import math
import os
from pathlib import Path
import tempfile
from urllib.parse import urlsplit

from PIL import Image

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from .convert_material_semantics import read_asset, slots, write_asset


def convert(source, texture, output, slot, color, double_sided):
    if output.is_symlink() or output.exists() or output.suffix.lower() != '.glb':
        raise ValueError('Choose a new .glb output')
    source, texture, output = source.resolve(), texture.resolve(), output.resolve()
    if source.suffix.lower() != '.glb' or output in (source, texture):
        raise ValueError('Expected a GLB source and distinct output')
    if type(double_sided) is not bool:
        raise ValueError('Expected a boolean for double-sided drawing')
    if (len(color) != 4
            or any(type(v) not in (int, float) or not math.isfinite(v) or not 0 <= v <= 1
                   for v in color)):
        raise ValueError('Base color requires four unit RGB and alpha values')
    document, tail = read_asset(source)
    index = slots(document).index(slot)
    if source.parent != output.parent:
        for item in document.get('buffers', []) + document.get('images', []):
            uri = item.get('uri', '')
            if uri and not urlsplit(uri).scheme and not uri.startswith('/'):
                raise ValueError('Keep the output beside the model to preserve relative resource URIs')
    png = texture.read_bytes()
    with Image.open(BytesIO(png)) as image:
        if image.format != 'PNG':
            raise ValueError('Expected PNG image data')
        image.verify()
    images = document.setdefault('images', [])
    samplers = document.setdefault('samplers', [])
    textures = document.setdefault('textures', [])
    image_index, sampler_index, texture_index = len(images), len(samplers), len(textures)
    images.append({'uri': 'data:image/png;base64,' + base64.b64encode(png).decode('ascii')})
    samplers.append({'magFilter': 9729, 'minFilter': 9985, 'wrapS': 10497, 'wrapT': 10497})
    textures.append({'source': image_index, 'sampler': sampler_index})
    original = document['materials'][index]
    material = {key: original[key] for key in ('name', 'extras') if key in original}
    material.update(alphaMode='BLEND', doubleSided=double_sided, pbrMetallicRoughness={
        'baseColorTexture': {'index': texture_index}, 'baseColorFactor': list(color),
        'metallicFactor': 0, 'roughnessFactor': 1})
    material.setdefault('extras', {})['azureRenderMaterial'] = {
        'schemaVersion': 2, 'class': 'generic', 'features': ['unlit-surface'],
        'surface': {'schemaVersion': 1, 'lighting': 'unlit'}}
    document['materials'][index] = material
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        candidate = Path(staging) / output.name
        write_asset(candidate, document, tail)
        os.link(candidate, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', required=True, type=Path)
    parser.add_argument('--texture', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--slot', required=True)
    parser.add_argument('--base-color', nargs=4, type=float, default=[1, 1, 1, 1])
    parser.add_argument('--double-sided', action='store_true')
    args = parser.parse_args()
    convert(args.input, args.texture, args.output, args.slot, args.base_color, args.double_sided)

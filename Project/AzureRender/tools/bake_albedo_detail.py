"""Bake a repeating color layer into a base-color PNG at the base image resolution."""
import argparse
import math
import os
from pathlib import Path
import tempfile

import numpy as np
from PIL import Image


def sample_axis(values, output_size, repeat, axis):
    values = np.moveaxis(values, axis, 0)
    size = len(values)
    footprint = size * repeat / output_size
    shape = (-1,) + (1,) * (values.ndim - 1)
    if footprint < 1:
        centers = (np.arange(output_size) + 0.5) * footprint - 0.5
        left = np.floor(centers).astype(int)
        weight = (centers - left).reshape(shape)
        result = values[left % size] * (1 - weight) + values[(left + 1) % size] * weight
    else:
        prefix = np.concatenate((np.zeros_like(values[:1]), np.cumsum(values, axis=0)))
        edges = np.arange(output_size + 1) * footprint
        left = np.floor(edges).astype(int)
        integral = ((left // size).reshape(shape) * prefix[-1] + prefix[left % size]
                    + (edges - left).reshape(shape) * values[left % size])
        result = np.diff(integral, axis=0) / footprint
    return np.moveaxis(result, 0, axis)


def bake(base, detail, output, repeat, opacity):
    if output.suffix.lower() != '.png' or output.exists() or output.is_symlink():
        raise ValueError('Choose a new output PNG')
    if len(repeat) != 2 or any(type(v) is not int or v < 1 for v in repeat):
        raise ValueError('Both repeat counts must be positive integers')
    if not math.isfinite(opacity) or not 0 <= opacity <= 1:
        raise ValueError('Opacity must be between zero and one')
    with Image.open(base) as image:
        pixels = np.array(image.convert('RGBA'))
    with Image.open(detail) as image:
        layer = np.asarray(image.convert('RGBA'))
    code = np.arange(256) / 255
    linear = np.where(code <= 0.04045, code / 12.92, ((code + 0.055) / 1.055) ** 2.4)
    alpha = layer[:, :, 3:] / 255
    weighted = np.concatenate((linear[layer[:, :, :3]] * alpha, alpha), axis=2)
    height, width = pixels.shape[:2]
    horizontal = sample_axis(weighted, width, repeat[0], 1)
    for left in range(0, width, 64):
        strip = pixels[:, left:left + 64, :3]
        sampled = sample_axis(horizontal[:, left:left + 64], height, repeat[1], 0)
        rgb = linear[strip] * (1 - sampled[:, :, 3:] * opacity) + sampled[:, :, :3] * opacity
        rgb = np.clip(rgb, 0, 1)
        encoded = np.where(rgb <= 0.0031308, rgb * 12.92, 1.055 * rgb ** (1 / 2.4) - 0.055)
        strip[:] = np.rint(encoded * 255).astype(np.uint8)
    image = Image.fromarray(pixels)
    if np.all(pixels[:, :, 3] == 255):
        image = image.convert('RGB')
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        candidate = Path(staging) / 'detail.png'
        image.save(candidate)
        os.link(candidate, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', type=Path, required=True)
    parser.add_argument('--detail', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--repeat', type=int, nargs=2, required=True)
    parser.add_argument('--opacity', type=float, required=True)
    args = parser.parse_args()
    bake(args.base, args.detail, args.output, args.repeat, args.opacity)

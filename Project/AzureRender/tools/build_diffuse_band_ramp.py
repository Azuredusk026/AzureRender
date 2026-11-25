"""Build a linear single-row diffuse ramp for a stepped sRGB palette."""
import argparse
import json
import os
from pathlib import Path
import tempfile

import numpy as np
from PIL import Image


def make_ramp(thresholds, colors, width, *, widths=None):
    edges = np.asarray(thresholds, dtype=float)
    rgb = np.asarray(colors, dtype=float)
    if (edges.ndim != 1 or not np.isfinite(edges).all() or np.any(edges <= 0)
            or np.any(edges >= 1) or np.any(np.diff(edges) <= 0)):
        raise ValueError('Thresholds must increase strictly inside the unit interval')
    if rgb.shape != (len(edges) + 1, 3) or not np.all((rgb >= 0) & (rgb <= 1)):
        raise ValueError('Expected one unit sRGB triplet per band')
    if type(width) is not int or width < 1:
        raise ValueError('Width must be a positive integer')
    linear = np.where(rgb <= .04045, rgb / 12.92, ((rgb + .055) / 1.055) ** 2.4)
    luminance = linear @ np.array([.2126, .7152, .0722])
    scale = float(luminance.min())
    alpha = (luminance - scale) / (1 - scale) if scale < 1 else np.ones(len(rgb))
    pixels = np.column_stack((linear, alpha))
    widths = np.zeros_like(edges) if widths is None else np.asarray(widths, dtype=float)
    if widths.shape != edges.shape or not np.all((widths >= 0) & (widths <= 1)):
        raise ValueError('Expected one unit transition width per threshold')
    coords = (np.arange(width) + .5) / width
    samples = np.tile(pixels[0], (width, 1))
    for edge, span, color in zip(edges, widths, pixels[1:]):
        if span == 0:
            samples[coords >= edge] = color
        else:
            start, end = max(0, edge - span / 2), min(1, edge + span / 2)
            if end == start:
                samples[coords >= edge] = color
                continue
            weight = np.clip((coords - start) / (end - start), 0, 1)
            samples += weight[:, None] * (color - samples)
    return Image.fromarray(np.rint(samples[None, :, :] * 255).astype(np.uint8)), scale


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--thresholds', nargs='*', type=float, default=[])
    parser.add_argument('--color', action='append', nargs=3, type=float, required=True)
    parser.add_argument('--widths', nargs='*', type=float)
    parser.add_argument('--width', type=int, default=256)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    image, scale = make_ramp(args.thresholds, args.color, args.width, widths=args.widths)
    if args.output.suffix.lower() != '.png' or args.output.exists() or args.output.is_symlink():
        parser.error('Choose a new PNG output')
    with tempfile.TemporaryDirectory(dir=args.output.parent) as folder:
        path = Path(folder) / 'ramp.png'
        image.save(path)
        os.link(path, args.output)
    print(json.dumps({'shadowScale': scale}, allow_nan=False))

"""Bake linear RGB lift, gamma and gain from four-component color wheels."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import tempfile

import numpy as np

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from endfield_native.color_grading import decode_logc3, write_azlut


LUMINANCE = np.array([0.2126729, 0.7151522, 0.072175])


def prepare_wheels(config):
    prepared = []
    for name, weight in [('lift', 0.15), ('gamma', 0.8), ('gain', 0.8)]:
        wheel = config[name]
        if (not isinstance(wheel, list) or len(wheel) != 4
                or any(type(v) not in (int, float) or not math.isfinite(v) for v in wheel)
                or not all(0 <= v <= 1 for v in wheel[:3]) or not -1 <= wheel[3] <= 1):
            raise ValueError(f'{name} requires three unit RGB channels and a signed unit offset')
        rgb = np.array(wheel[:3])
        rgb = weight * np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
        value = rgb - rgb @ LUMINANCE + wheel[3]
        if name == 'gamma':
            value = 1 / np.maximum(0.001, value + 1)
        elif name == 'gain':
            value += 1
        prepared.append(value)
    return prepared


def apply_color_boost(linear, settings):
    limits = {'brightness': (0, 2), 'contrast': (0.5, 1.5), 'saturation': (-2, 3)}
    if not isinstance(settings, dict) or settings.keys() != limits.keys():
        raise ValueError('colorBoost requires brightness, contrast and saturation')
    for name, (low, high) in limits.items():
        value = settings[name]
        if type(value) not in (int, float) or not low <= value <= high:
            raise ValueError(f'{name} must be a number in [{low},{high}]')
    chroma = np.clip(np.ptp(linear, axis=-1, keepdims=True), 0, 1)
    strength = settings['saturation'] * (1 - chroma)
    luma = linear @ [0.299, 0.587, 0.114]
    colored = linear * (1 + strength * (linear - luma[..., None]))
    contrast = 1 + (settings['contrast'] - 1) / 2.2
    return settings['brightness'] * (colored * contrast + 0.5 * (1 - contrast))


def build_lut(config):
    expected = {'schemaVersion', 'dimension', 'toneMapping', 'lift', 'gamma', 'gain'}
    if (not isinstance(config, dict) or set(config) - {'colorBoost'} != expected
            or type(config['schemaVersion']) is not int or config['schemaVersion'] != 1):
        raise ValueError('Invalid color wheel configuration')
    size = config['dimension']
    if type(size) is not int or not 2 <= size <= 64:
        raise ValueError('LUT dimension must be an integer in [2,64]')
    mapping = config['toneMapping']
    if mapping not in ('clip', 'aces-fitted'):
        raise ValueError('Choose clip or aces-fitted tone mapping')
    lift, gamma, gain = prepare_wheels(config)
    green, blue, red = np.indices((size, size, size))
    coordinates = np.stack((red, green, blue), axis=-1) / (size - 1)
    linear = np.maximum(0, decode_logc3(coordinates))
    if 'colorBoost' in config:
        linear = apply_color_boost(linear, config['colorBoost'])
    lifted = np.maximum(0, linear * gain + lift)
    # Clipped output is bounded above at one. The fitted curve saturates by 8.
    # Bounding its input in log space keeps aggressive legal gamma values finite.
    limit = 1 if mapping == 'clip' else 8
    with np.errstate(divide='ignore'):
        radiance = np.exp(np.minimum(math.log(limit), gamma * np.log(lifted)))
    if mapping == 'aces-fitted':
        radiance = radiance * (2.51 * radiance + 0.03) / (radiance * (2.43 * radiance + 0.59) + 0.14)
    rgb = np.clip(radiance, 0, 1)
    rgba = np.concatenate((rgb, np.ones((*rgb.shape[:-1], 1))), axis=-1)
    return rgba.reshape(size, size * size, 4).astype('<f4')


def convert(source, output):
    source, output = source.resolve(), output.resolve()
    if output == source or output.exists() or output.suffix.lower() != '.azlut':
        raise ValueError('Choose a new .azlut output path')
    content = source.read_bytes()
    pixels = build_lut(json.loads(content))
    fingerprint = hashlib.sha256(content).hexdigest()
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        candidate = Path(staging) / output.name
        write_azlut(candidate, pixels, fingerprint, generator='azure.color-wheel-lut', generator_version=1)
        os.link(candidate, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    convert(args.input, args.output)

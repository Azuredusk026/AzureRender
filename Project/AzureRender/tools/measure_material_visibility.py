"""Measure a material in pixels confirmed by depth labels and a hidden-draw control."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def measure(reference, baseline, hidden, candidate, labels, label, crop):
    frames = (reference, baseline, hidden, candidate)
    if (reference.ndim != 3 or reference.shape[2] != 3 or labels.ndim != 2
            or labels.shape != reference.shape[:2] or labels.dtype.kind not in 'ui'
            or any(img.shape != reference.shape or img.dtype != np.uint8 for img in frames)):
        raise ValueError('Expected equal-sized RGB8 frames and an integer label image')
    height, width = labels.shape
    x0, y0, x1, y1 = crop
    if not (0 <= x0 < x1 <= width and 0 <= y0 < y1 <= height):
        raise ValueError('Crop must be a nonempty rectangle inside the images')
    region = np.s_[y0:y1, x0:x1]
    depth = labels[region] == label
    confirmed = depth & (baseline[region] != hidden[region]).any(axis=2)
    expected = reference[region][confirmed].astype(np.int16)
    base = baseline[region][confirmed]
    test = candidate[region][confirmed]
    return {
        'depthPixels': int(depth.sum()),
        'confirmedPixels': len(expected),
        'baselineMAD': float(np.abs(base - expected).mean()) if len(expected) else None,
        'candidateMAD': float(np.abs(test - expected).mean()) if len(expected) else None,
        'changedPixels': int((base != test).any(axis=1).sum()),
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('reference', 'baseline', 'hidden', 'candidate', 'labels'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--label', type=int, required=True)
    parser.add_argument('--crop', type=int, nargs=4, metavar=('X0', 'Y0', 'X1', 'Y1'))
    args = parser.parse_args()
    frames = []
    for path in (args.reference, args.baseline, args.hidden, args.candidate):
        with Image.open(path) as image:
            frames.append(np.array(image.convert('RGB')))
    with Image.open(args.labels) as image:
        labels = np.array(image)
    result = measure(*frames, labels, args.label, args.crop or (0, 0, labels.shape[1], labels.shape[0]))
    print(json.dumps(result, allow_nan=False))

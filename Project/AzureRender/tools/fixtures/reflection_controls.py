"""Shared camera, tolerances and JSON output for the reflection experiments."""
import json
import math

import numpy as np


WIDTH, HEIGHT = 320, 240
CAMERA = np.array([0., 2.2, 5.])
PITCH = math.atan2(CAMERA[1], CAMERA[2])
FORWARD = np.array([0., -math.sin(PITCH), -math.cos(PITCH)])
UP = np.array([0., math.cos(PITCH), -math.sin(PITCH)])
FOV = math.radians(55.)
LEFT, RIGHT = -.7, .7
TARGET_Y, HALF = 1., .4
SOURCE_RGB = [.8, .04, .015]
# Broad engineering thresholds; geometric alignment and color are both required.
BUDGETS = dict(minimumRedSignal=.003, minimumActivePixels=12,
               redPixelThreshold=.005, minimumEnergyInsideExpected=.65,
               maximumCentroidErrorPixels=9., maximumCompatibilityByteError=2,
               maximumBeautyIsolationMeanLinearError=.015,
               maximumSuppressedSignalRatio=.25)
SSR = dict(schemaVersion=1, enabled=True, maxDistance=12., thickness=.15,
           normalBias=.03, maxSteps=128, maxRoughness=.7, edgeFade=.08, strength=1.)


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2)+'\n', encoding='utf-8')

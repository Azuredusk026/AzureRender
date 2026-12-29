"""Analytic height fog, camera reentry and volume reference sampling."""
import math
import struct

import numpy as np

from .color import linear


BAKED_HEIGHT_CASES = ('baked-height-base', 'baked-height-moved')
BAKED_HEIGHT_DIMS = (16, 16, 24)
CASES = ('analytic-only', 'combined', 'camera-mismatch', 'orthographic', 'offset',
         'height-only', 'additive', 'msaa', 'far-background', 'far-background-msaa', 'camera-reentry', *BAKED_HEIGHT_CASES)
CAMERA_REENTRY_OFFSETS = [(0., 0.), (.125, .0625), (.25, .125), (.25, .125), (.125, .0625), (0., 0.)]
CAMERA_REENTRY_FRAMES = 10


def analytic_settings(kind):
    aerial=dict(schemaVersion=1,density=.2,heightFalloff=.13,referenceHeight=1,
        startDistance=.25,extinction=[.3,.8,1.2],rayleighColor=[.1,.2,.3],
        mieColor=[.4,.3,.2],ambientColor=[.05,.1,.2],sunDirection=[0,1,0],
        anisotropy=.45,radianceScale=1,phaseDenominatorFloor=.001,minimumHeightDelta=.01)
    height=dict(schemaVersion=1,startViewDepth=1,minimumTransmittance=.2,
        transmittanceBias=[.01,-.001,0,.0005],layers=[
            dict(density=.08,heightFalloff=.12,referenceHeight=2,scatteringColor=[.2,.4,.6]),
            dict(density=.04,heightFalloff=.03,referenceHeight=0,scatteringColor=[.3,.1,.2])])
    return dict(schemaVersion=1,aerial=None if kind=='height-only' else aerial,height=height)


def transport(settings,origin,point):
    delta=point-origin;distance=float(np.linalg.norm(delta));direction=delta/distance
    air_t=np.ones(3);air_s=np.zeros(3)
    if settings['aerial']:
        a=settings['aerial'];q=max(-a['heightFalloff']*delta[1],a['minimumHeightDelta'])
        column=a['density']*max(0,distance-a['startDistance'])*math.exp(-a['heightFalloff']*(point[1]-a['referenceHeight']))*(-math.expm1(-q))/q
        air_t=np.exp(-column*np.array(a['extinction']));mu=float(direction@np.array(a['sunDirection']));g=a['anisotropy']
        phase_r=3/(16*math.pi)*(1+mu*mu);phase_m=(1-g*g)/max(4*math.pi*(1+g*g-2*g*mu)**1.5,a['phaseDenominatorFloor'])
        color=np.clip(np.array(a['rayleighColor'])*phase_r+np.array(a['mieColor'])*phase_m+np.array(a['ambientColor']),0,1)*a['radianceScale']
        air_s=color*(1-air_t)
    h=settings['height'];height_t=1.;height_s=np.zeros(3)
    depth=-delta[2]
    if depth>h['startViewDepth']:
        start=origin+delta*(h['startViewDepth']/depth);length=float(np.linalg.norm(point-start))
        for layer in h['layers']:
            q=-layer['heightFalloff']*(point[1]-start[1]);average=math.expm1(q)/q if abs(q)>1e-10 else 1
            optical=layer['density']*length*math.exp(-layer['heightFalloff']*(start[1]-layer['referenceHeight']))*average
            t=math.exp(-optical);height_s+=height_t*np.array(layer['scatteringColor'])*(1-t);height_t*=t
        b=h['transmittanceBias'];adjusted=np.clip(max(height_t,h['minimumTransmittance'])+np.clip(b[0]+distance*b[1],0,1)+np.clip(b[2]+distance*b[3],0,1),0,1)
        height_s*=(1-adjusted)/(1-height_t);height_t=adjusted
    return height_t*air_t,height_s+height_t*air_s
def fixture_ray(view, camera, u, v):
    offset_x, offset_y = view['projectionOffset']
    ortho = view['projection'] == 'orthographic'
    half_height = view['orthographicHeight'] * .5 if ortho else math.tan(view['fieldOfViewRadians'] * .5)
    x = (2*u - 1 - offset_x) * half_height
    y = (1 - 2*v + offset_y) * half_height
    if ortho:
        return camera + np.array([x, y, 0]), np.array([0, 0, -1])
    return camera, np.array([x, y, -1])


def bake_height_volume(view, projection):
    width, height, depth_count = BAKED_HEIGHT_DIMS
    depth_scale, depth_bias, log_scale = projection['depthEncoding']
    settings = analytic_settings('height-only')
    camera = np.array(view['position'])
    rays = []
    for y in range(height):
        v = (y + .5) / height
        if projection['pixelOrigin'] == 'lower-left':
            v = 1 - v
        for x in range(width):
            rays.append(fixture_ray(view, camera, (x + .5) / width, v))
    payload = bytearray(b'AZFOG001' + struct.pack('<3I', *BAKED_HEIGHT_DIMS))
    for z in range(depth_count):
        coordinate = (z + .5) / depth_count
        depth = (2**(coordinate / log_scale) - depth_bias) / depth_scale
        for origin, direction in rays:
            transmittance, scatter = transport(settings, origin, origin + direction * depth)
            payload.extend(struct.pack('<4e', *scatter, transmittance[0]))
    return payload


def frame_errors(pixels, kind, view, camera, volume_enabled):
    size = pixels.shape[0]
    settings = analytic_settings('height-only' if kind in BAKED_HEIGHT_CASES else kind)
    errors = []
    for x, y, covered in [(size//2, size//2, True), (size//2+4, size//2-4, True), (size//10, size//10, False)]:
        scatter = np.array([.03125, .0625, .125])
        if kind in ('gradient', 'resize'):
            uv = (np.floor((np.array([x, y]) + .5) * 128 / size) + .5) / 128
            xy = np.clip(uv * 2 - .5, 0, 1)
            scatter = np.array([xy[0]*.125, xy[1]*.0625, .03125]).astype(np.float16).astype(float)

        def fog(color, depth, additive=False):
            origin, direction = fixture_ray(view, camera, (x + .5) / size, (y + .5) / size)
            t, s = transport(settings, origin, origin + direction * depth)
            if volume_enabled:
                t = .5 * t
                s = scatter + .5 * s
            return color * t + (0 if additive else s)

        expected = fog(np.array([.07, .09, .11]), view['farPlane'] if kind.startswith('far-background') else 5)
        if covered:
            front = np.array([.45, .25, .1])
            front_color = front if kind == 'none' else fog(front, 3, kind == 'additive')
            expected = expected + front_color * .5 if kind == 'additive' else (expected + front_color) * .5
        actual = linear(pixels[y, x])
        error = float(np.max(abs(actual - expected)))
        assert error <= .008, (kind, camera.tolist(), x, y, actual.tolist(), expected.tolist(), error)
        errors.append(error)
    return max(errors)

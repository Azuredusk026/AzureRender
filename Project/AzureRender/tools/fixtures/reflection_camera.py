"""Reference masks for the moving floor and wall reflection cameras."""
import math

import numpy as np

from . import reflection_controls as lab


FPS = 24
FRAMES = 12
CHECK_FRAMES = (0, 5, 8, 11)
ROUGHNESS = (.12, .32, .52, .82)
EDGES = (-4., -.30, 0., .30, 4.)
LAYOUTS = {
    'floor': dict(half_width=1.25, half_height=.36, height=.96, depth=0.,
                  start=(-.55, 2.2, 5.), travel=(1.3, -.16, -.5), turn=11.),
    'wall': dict(half_width=1.20, half_height=.46, height=1.14, depth=.46,
                 start=(-.60, 2.45, 5.4), travel=(1.50, -.25, -.72), turn=-9.),
}
# Equal total energy at each mip lets chromaticity report the blend separately
# from the BRDF weight, which varies with the angle to the surface.
MIP_COLORS = np.asarray([[.09 + .055*i, .49 - .055*i, .14] for i in range(8)])
RED_THRESHOLD = lab.BUDGETS['redPixelThreshold']


def world(layout, points):
    result = np.asarray(points, dtype=float)
    if layout == 'wall':
        result = result[..., [1, 0, 2]].copy()
        result[..., 1] *= -1
    return result


def position(layout, frame):
    data = LAYOUTS[layout]
    amount = np.clip((frame-3)/5, 0, 1)
    return world(layout, np.asarray(data['start']) + amount*np.asarray(data['travel']))


def camera_angle(layout, frame, rotate=False):
    data = LAYOUTS[layout]
    return math.atan2(data['start'][1], data['start'][2])+math.radians(data['turn'])*np.clip((frame-3)/5, 0, 1)*rotate


def direction(layout, frame=0, rotate=False):
    angle = camera_angle(layout, frame, rotate)
    return world(layout, [0., -math.sin(angle), -math.cos(angle)])


def basis(layout, forward=None):
    if forward is None:
        forward = direction(layout)
    right = np.cross(forward, [0., 1., 0.])
    right /= np.linalg.norm(right)
    return forward, right, np.cross(right, forward)


def project(layout, points, camera, forward):
    forward, right, up = basis(layout, forward)
    relative = world(layout, points) - camera
    depth = relative @ forward
    assert np.min(depth) > 0
    focal = lab.HEIGHT/(2*math.tan(lab.FOV/2))
    return np.column_stack((lab.WIDTH/2 + focal*(relative @ right)/depth,
                            lab.HEIGHT/2 - focal*(relative @ up)/depth))


def oracle(layout, camera, width=lab.WIDTH, height=lab.HEIGHT, *, forward=None):
    """Intersect pixel rays with the receiver and reflected rays with the emitter."""
    forward, right, up = basis(layout, forward)
    ys, xs = np.indices((height, width), dtype=float)
    focal = height/(2*math.tan(lab.FOV/2))
    ray = (forward + ((xs+.5-width/2)/focal)[..., None]*right
           - ((ys+.5-height/2)/focal)[..., None]*up)
    # Fixture-space mapping is an orthogonal rotation. The wall maps x -> -y.
    if layout == 'wall':
        camera = np.asarray([-camera[1], camera[0], camera[2]])
        ray = np.stack((-ray[..., 1], ray[..., 0], ray[..., 2]), axis=-1)
    else:
        camera = np.asarray(camera)

    data = LAYOUTS[layout]
    with np.errstate(divide='ignore', invalid='ignore'):
        distance = -camera[1]/ray[..., 1]
        receiver = camera + distance[..., None]*ray
        reflected = ray * [1, -1, 1]
        step = (data['depth'] - receiver[..., 2])/reflected[..., 2]
        hit = receiver + step[..., None]*reflected
    target_u = hit[..., 0]/data['half_width']
    target_v = (hit[..., 1] - data['height'])/data['half_height']
    valid = (distance > 0) & (step > 0) & (np.abs(receiver[..., 2]) < 3.9)
    valid &= (np.abs(target_u) < .80) & (np.abs(target_v) < .80)
    # The positive cohort has an on-screen source with a margin greater
    # than the configured screen-edge fade.
    world_camera = world(layout, camera)
    source_xy = project(layout, hit[valid], world_camera, forward)
    margin = lab.SSR['edgeFade']*np.array([lab.WIDTH, lab.HEIGHT])
    valid[valid] = ((source_xy >= margin) & (source_xy <= [lab.WIDTH-margin[0],
                                                         lab.HEIGHT-margin[1]])).all(axis=1)
    return [valid & (receiver[..., 0] > lo+.04) & (receiver[..., 0] < hi-.04)
            for lo, hi in zip(EDGES, EDGES[1:])]

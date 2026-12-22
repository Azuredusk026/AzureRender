"""Indexed weathered rock surfaces and shared polar PBR chart for OceanCoast."""

from dataclasses import dataclass
from functools import lru_cache
import numpy as np


TILE_SIZE = 1280
CAP_ANGLE = .75*np.pi
CAP_RADIUS = .47


@dataclass(frozen=True)
class Rock:
    centre: tuple
    radii: tuple
    yaw: float
    phase: float
    tilt: float


def make_rock(rng, centre, radius, _density, yaw):
    # Keep the same per-stone random stream for both mesh variants.
    return Rock(centre, radius, yaw, rng.uniform(0, 6), rng.uniform(-.34, .34))


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def unit(v):
    return v / np.maximum(1e-12, np.linalg.norm(v, axis=-1, keepdims=True))


def coverage(rock):
    # Spend detail in the surf zone. Detached offshore formations share the
    # same atlas and become less dense with distance from the foreshore.
    x, _, z = rock.centre
    return max(rock.radii) / (3.5 + .59 * np.hypot(x, z) + .006 * (x*x + z*z))


def resolution(rock):
    radius = max(rock.radii)
    density = coverage(rock)
    if density > .26:
        return 30
    if density > .18:
        return 20
    if density > .115:
        return 12
    if radius > 2 or density > .08:
        return 8
    if radius > .48 or density > .047:
        return 6
    return 3


@lru_cache(maxsize=6)
def cube(side):
    u = np.linspace(-1., 1., side)
    x, y = np.meshgrid(u, u)
    faces = [np.roll(np.stack((x, y, np.full_like(x, sign)), axis=-1), k, axis=-1)
             for k in range(3) for sign in (-1, 1)]
    return np.stack(faces, axis=0)


def weathered(rock, points):
    x, y, z = np.moveaxis(points, -1, 0)
    phase = rock.phase
    power = 4.6 + .87 * np.cos(phase * 2)
    r = (abs(x)**power + abs(y)**power + abs(z)**power)**(-1/power)
    # Oblique cleavage cuts on opposite faces leave broad shelves with
    # weathered arrises. Radial offsets keep both sides of a cube seam joined.
    for plane, limit in ((.63*x + .81*y + .36*z, .93 + .14*np.sin(phase)),
                         (-.44*x + .72*y - .66*z, .96 + .16*np.cos(phase)),
                         (-.7*x - .22*y + .78*z, .97 + .15*np.sin(phase*3))):
        bound = limit / np.maximum(.1, plane)
        r = np.minimum(r, bound) - .072 * np.maximum(0, 1 - abs(r-bound)/.072)**2 * .25
    x, y, z = x*r, y*r, z*r
    layer = y + .21*x - .14*z + .035*np.sin(3.4*z+phase)
    ledge = np.tanh(3.2*np.sin(11*layer + phase))
    erosion = (.061*np.sin(3*x + 2*z + phase)*np.cos(4*y-z)
               + .031*np.cos(7*z + y*3 + phase) + .017*np.sin(x*14 + 7*y - 8*z)
               + .022*ledge + .009*np.sin(20*z + 13*x + 2*phase)*np.cos(y*17-3*x))
    # Short oblique joints interrupt the main horizontal bedding.
    joint = abs(np.sin(4.1*x + 1.64*y + 2.8*z + .16*ledge + phase))
    notch = (1-smooth(.02, .25, joint))*smooth(-.46, .39, y + .45*z)
    r = 1 + erosion - .063*notch
    sx = (x*r + .21*y) * rock.radii[0]
    sy = (y*r + rock.tilt*x + .13*z + .055*np.sin(4*x+phase)) * rock.radii[1]
    sz = z*r * rock.radii[2]
    c, s = np.cos(rock.yaw), np.sin(rock.yaw)
    return np.stack((c*sx-s*sz, sy, s*sx+c*sz), axis=-1)


@lru_cache(maxsize=6)
def topology(steps):
    side = steps+1
    coord = cube(side)
    first = np.arange(side**2).reshape(side, side)[:-1, :-1].reshape(-1, 1)
    indices = (first + [0, side, 1, 1, side, side+1]).reshape(-1, 3)
    triangles = np.concatenate([i*side*side + (indices if i % 2 == 0 else indices[:, ::-1])
                                for i in range(6)])
    # Share normals at chart boundaries, keeping a separate UV and tangent
    # only where the face changes. The integer cube is exact at every pole.
    key = np.rint((coord.reshape(-1, 3)+1)*steps*.5).astype(int)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    return triangles, weld.reshape(-1)


def geometry(rock, material):
    steps = resolution(rock)
    p = weathered(rock, cube(steps+1)).reshape(-1, 3)
    tri, weld = topology(steps)
    faces = p[tri]
    area = np.cross(faces[:, 1]-faces[:, 0], faces[:, 2]-faces[:, 0])
    sums = np.zeros((weld.max()+1, 3))
    face = unit(area)[:, None, :]
    for j in range(3):
        np.add.at(sums, weld[tri[:, j]], face[:, 0])
    normals = unit(sums)
    corners = weld[tri]
    for _ in range(10):
        missing = np.maximum(0., .19 - np.sum(face * normals[corners], axis=-1))
        if missing.max() < 1e-5:
            break
        delta = np.zeros_like(normals)
        np.add.at(delta, corners.ravel(), (missing[..., None]*face).reshape(-1, 3))
        normals = unit(normals + delta)
    normals = normals[weld]
    uv = coordinates(rock, material, p, steps)
    return p + rock.centre, normals, uv, tri


def coordinates(rock, material, p, steps):
    # Map the entire exposed cap and all four walls onto one disk. The only
    # chart cut is on the underside. Every rotation sees the same wet band.
    x, y, z = np.moveaxis(cube(steps+1), -1, 0)
    radial = np.hypot(x, z)
    angle = np.arctan2(radial, y)
    # Anchor the wet skirt to the shoreline using the stone's actual height.
    altitude = (p[:, 1].reshape(y.shape) + rock.centre[1])/max(.36, rock.radii[1])
    bias = .12 if material == 2 else 0.
    angle = angle + np.sin(angle)*np.clip(.19*(np.cos(angle)-altitude) + bias - .084, -.26, .23)
    radius = CAP_RADIUS * angle / CAP_ANGLE
    cs, sn = np.cos(rock.phase), np.sin(rock.phase)
    q = radius / np.maximum(radial, 1e-8)
    u = .5 + q*(cs*x - sn*z)
    v = .5 + q*(sn*x + cs*z)
    if material == 3:
        # A pale, separate quartz patch fits in the top right corner.
        u, v = .914 + (u-.5)*.16, .086 + (v-.5)*.16
    u[4], v[4] = .086 + .073*x[4], .086 + .073*z[4]
    return np.stack((u, v), axis=-1).reshape(-1, 2)


def tile_noise(rng, rows, columns):
    # Integer lattice periods make the detail repeat horizontally.
    def axis(count):
        q = np.arange(TILE_SIZE, dtype=np.float32)*count/TILE_SIZE
        i = q.astype(int)
        return i, smooth(0, 1, q-i)
    i, t = axis(columns)
    j, r = axis(rows)
    data = rng.standard_normal((rows, columns)).astype(np.float32)
    row = data[:, i]*(1-t) + data[:, (i+1) % columns]*t
    return row[j]*(1-r[:, None]) + row[(j+1) % rows]*r[:, None]


def mineral_maps(seed):
    rng = np.random.default_rng(seed)
    v, u = np.mgrid[:TILE_SIZE, :TILE_SIZE] / TILE_SIZE
    broad, plates, chips, grains, salt, speck = [
        tile_noise(rng, n, n) for n in (6, 14, 42, 127, 389, TILE_SIZE)]
    grain = .7*salt + .62*speck
    x, z = u-.5, v-.5
    radial = np.hypot(x, z)
    angle = radial * CAP_ANGLE / CAP_RADIUS
    # Fracture and bedding directions differ. Their large scale distortions
    # follow the strata while the finer grains also perturb the roughness.
    bed = (np.cos(angle) + .61*x - .38*z + .023*broad + .008*plates
           + .0021*chips + .00068*grains)
    stratum = np.sin(bed*42 + .67*plates + .25*chips)
    lamina = np.sin(bed*141 + .55*plates + .37*chips + .2*grains)
    vein = (1-smooth(.016, .096, abs(np.sin(10*bed + .26*plates + .035*chips))))*smooth(-.92, .63, broad)
    cut = abs(np.sin(19*x + 13*z + .51*broad + .16*plates + .052*chips + .018*grains))
    joint = (1-smooth(.014, .087, cut))*smooth(-.76, .57, chips*.43 + plates)
    chip = smooth(.7, 1.5, .58*plates + .58*chips + .38*grains + .22*salt)
    crack = (1-smooth(.018, .175, abs(stratum)))*smooth(-.29, 1., plates + .48*chips)
    pits = smooth(1.02, 1.91, salt + grains*.44 + .3*speck)
    stain = smooth(-.23, 1.38, .8*broad + .64*plates + .31*chips + .17*grains)
    light = smooth(.476, .495, radial)*(u>.5)*(v<.5)
    wet = smooth(.115, .305, radial + .014*plates + .005*chips + .002*grains)*(1-light)
    value = (8*broad + 7*plates + 7*chips + 9*grains + 16*grain + 4*stratum +
             3*lamina + 29*vein - 37*joint - 17*crack - 12*chip - 22*pits)
    rgb = np.array([96, 100, 102]) + value[..., None]
    rgb += stain[..., None]*[33, 17, 5] + light[..., None]*[69, 54, 37]
    rgb *= 1-.32*wet[..., None]
    rough = np.clip(.84 - .37*wet + .044*chips + .064*grain + .06*crack - .08*vein, .31, .97)
    height = (.0026*plates + .0015*chips + .00057*grains + .00018*grain +
              .0006*stratum + .00013*lamina - .002*joint - .00078*crack +
              .00053*vein - .00057*pits - .0016*chip)

    def slope(axis):
        return (np.roll(height, -1, axis) - np.roll(height, 1, axis)) * (.39*TILE_SIZE)

    tangent = unit(np.stack((-slope(1), -slope(0), np.ones_like(u)), axis=-1))
    orm = np.stack((np.ones_like(u), rough, np.zeros_like(u)), axis=-1)
    return (np.clip(rgb, 1, 254).astype(np.uint8), np.rint(255*orm).astype(np.uint8),
            np.rint((tangent*.5 + .5)*255).astype(np.uint8))

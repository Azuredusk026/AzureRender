"""观测站的玄武岩、沙波和钙质沉积。每个图层有独立的随机数序列。"""
from functools import lru_cache

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from marine_geometry import (SEED, X, Y, Z, angles, cube_charts, grid, patch,
                             smooth, surface, unit, value_noise)


# 每行给出岩心位置、三个半轴和走向。浅沙沟从镜头右下方向左后方延伸。
OUTCROPS = (
    (-2.64, 2.56, 1.49, .63, .81, .41), (-1.28, 3.21, .94, .39, .70, -.35),
    (-.35, 3.95, .88, .30, .55, .53), (3.81, 2.71, 1.28, .66, .87, -.36),
    (4.68, 1.34, 1.53, 1.28, .93, .12), (5.18, -.35, 1.28, .97, 1.09, -.71),
    (-3.95, 1.23, 1.35, 1.12, .85, .35), (-4.64, -.11, 1.17, .66, .79, -.27),
    (-5.73, -1.25, 1.42, 1.94, 1.74, .71), (-6.73, -2.6, 1.64, 2.85, 1.37, -.52),
    (-1.59, -4.28, 1.64, .58, .92, .19), (.10, -3.63, 1.37, .73, .84, .09),
    (2.98, -3.72, 1.79, 1.38, 1.21, .56), (4.24, -2.81, 1.54, 1.84, 1.28, .51),
    (5.81, -3.55, 2.38, 1.75, 1.82, .14), (-7.51, 2.22, 2.13, 1.63, 1.62, .24),
    (-8.16, -5.61, 2.51, 2.82, 1.83, -.16), (-5.67, -6.84, 1.97, 1.17, 1.52, -.15),
    (-3.42, -9.94, 2.32, .98, 1.93, .31), (.01, -9.98, 1.45, 1.17, 1.69, .14),
    (3.14, -8.78, 2.03, 1.54, 1.68, .11), (6.13, -6.75, 2.34, 3.11, 1.70, -.35),
    (-8.77, -8.88, 2.14, 5.21, 1.86, -.54), (6.44, -8.32, 1.72, 3.32, 1.27, .29),
    # 侧湾保留 2、7、15 米的消光标板，岩脊遮住主镜头与标板之间的视线。
    (8.08, -2.47, 2.45, 5.25, 1.62, 1.42), (8.43, .23, 2.52, 4.21, 1.85, 1.39),
    (8.48, -5.12, 2.69, 5.14, 1.74, 1.39), (7.80, 2.76, 2.16, 3.02, 1.52, 1.37)
)
SAND_SPAN = 13.
SAND_SCALE = .932
# 耐压相机沿探照灯的原遮挡射线后移，锚座周围保留检修间隙。
CAMERA_BASE = (1.312, -.324)
FOOTINGS = ((0., 0., 1.13), (-2.79, -1.76, .97), (*CAMERA_BASE, .82), (2.6, .9, .76))


STARS = ((-.561, 1.678, .207, .25), (1.226, 2.163, .129, .53), (-1.7, -2.02, .16, .35))


def meadow_sites():
    """每行给出一组草丛的高度和五个根位。沙地接触阴影与蒙皮共用根位。"""
    # 叶片随水流摆动时，给盘状珊瑚、柳珊瑚和仪器保留间隙。
    for height, *points in (
        (.83, (-2.789, 1.184), (-2.990, 1.047), (-2.520, 1.069), (-2.613, 1.030), (-2.880, 1.071)),
        (.59, (-2.589, 1.538), (-2.308, 1.201), (-2.189, 1.255), (-2.405, .959), (-2.444, 1.478)),
        (.49, (-1.573, 1.999), (-1.400, 2.186), (-1.481, 2.075), (-1.217, 2.256), (-1.665, 2.290)),
        (.42, (-2.233, 3.095), (-.455, 2.980), (-.583, 2.694), (-.497, 2.612), (-1.129, 2.420)),
        (.53, (-.632, 4.331), (-.511, 4.490), (-.473, 2.789), (-.633, 4.421), (-.434, 3.208)),
        (.37, (.887, 3.962), (.835, 4.005), (.579, 4.103), (1.112, 3.459), (.857, 3.903)),
        (.54, (-3.698, -1.105), (-2.896, -.772), (-2.552, -.981), (-3.638, -1.044), (-3.285, -2.011)),
        (.46, (3.131, .619), (3.162, .438), (3.305, .388), (2.743, .438), (3.018, .609)),
        (.72, (2.415, 3.364), (4.107, 3.393), (2.084, 2.088), (4.492, 3.093), (4.591, 2.246)),
        (.58, (2.420, 1.757), (3.073, .472), (2.348, 1.805), (2.198, 1.791), (2.906, 1.905)),
        (.69, (3.022, .392), (3.193, .336), (2.906, .253), (2.907, .380), (3.721, .734)),
        (.78, (3.294, -.736), (3.382, -.939), (4.244, -1.120), (3.268, -.942), (3.677, -.391)),
        (.85, (4.143, -1.316), (4.655, -1.289), (4.323, -1.237), (3.953, -1.188), (4.789, -1.013)),
        (1.08, (-3.480, -1.003), (-4.765, -.974), (-4.131, -1.291), (-4.206, -1.476), (-4.060, -1.082)),
        (.65, (-2.144, -3.154), (-2.066, -3.299), (-1.770, -3.116), (-2.299, -3.194), (-2.058, -3.412)),
        (.57, (-1.199, -3.392), (-1.269, -3.268), (-1.334, -4.614), (-1.563, -3.228), (-2.256, -4.382)),
        (.65, (.751, -3.247), (.900, -3.220), (1.189, -3.062), (.781, -3.377), (.764, -3.562)),
        (.71, (1.776, -2.511), (1.672, -3.191), (2.681, -2.454), (1.845, -3.289), (2.033, -3.194)),
        (.31, (-1.340, -.465), (-1.937, -.298), (-1.616, -.154), (-1.598, -.340), (-1.326, -.544)),
        (.24, (-.965, .560), (-.937, .908), (-1.113, .479), (-.437, .792), (-1.109, .948)),
        (.22, (1.429, 1.941), (1.995, 2.078), (1.486, 1.702), (1.396, 2.036), (1.491, 2.138)),
        (.35, (1.775, -.718), (2.213, -.921), (2.438, -1.000), (1.922, -.246), (1.835, -.588)),
    ):
        for k, (x, z) in enumerate(points):
            yield x, z, height, k


def sand_wave(x, z):
    """水流绕过礁石后，沙脊在分叉处逐渐消失。返回相位与波幅。"""
    # 两列沙脊在同一曲面上汇合。相位相抵的区域形成分叉和缓坡。
    drift = 1.6*np.sin(1.73*x+.78*z)+1.26*np.sin(2.41*z-.85*x)
    drift += .64*np.sin(3.64*x+2.91*z+.4*drift)+.16*np.sin(8.35*x-1.92*z)
    phase = 2*np.pi*(3.17*z-.63*x)+drift
    cross = 2*np.pi*(3.86*z+.14*x)+.72*drift+1.76*np.cos(1.85*x-1.53*z)
    fork = np.sin(1.75*x+.92*z)+.69*np.sin(.96*x-2.4*z)
    u = smooth(-1.24, 1.42, fork)
    a = (1.-u)*np.sin(phase)+u*np.sin(cross)
    lee = np.cos(2.73*x+.55*z)+.72*np.sin(z*3.11-x)+.48*np.cos(5.34*x-2.61*z)
    cover = .12+.88*smooth(-1.05, .85, lee)
    # 基座旁的回流冲平沙纹。相机与系泊座之间保留浅的回流沟。
    for px, pz, diameter in FOOTINGS:
        distance = ((x-px)/diameter)**2+((z-pz)/diameter)**2
        cover *= .22+.78*smooth(.17, 1.11, distance)
    return a, cover


def bed(x, z):
    """波高以米计。边缘下切至远海，侧湾与主岩架同深。"""
    d = np.hypot(x*.95, z)
    bay = smooth(7., 10., x)*(1.-smooth(18., 22., x))*(1.-smooth(11., 15., abs(z)))
    edge = d+.89*np.sin(z*.4)+1.44*np.sin(x*.55)
    a, cover = sand_wave(x, z)
    ripple = .045*np.sin(1.2*x+.8*z)+.046*np.cos(1.8*z-.71*x)
    ripple += .009*cover*(a+.18*a*a)*(1.-smooth(3.8, 5.7, d))
    undulation = .17*np.sin(.55*x+.23*z)*np.cos(z*.85)+.29*np.sin(1.35*z-x*.27)
    return -11.17+ripple+(1.-bay)*(smooth(3., 8., d)*undulation-20.*smooth(9., 26., edge))


@lru_cache(maxsize=1)
def sand_grid():
    k = np.r_[np.linspace(-34., -6.5, 21)[:-1], np.linspace(-6.5, -4., 16)[:-1],
              np.linspace(-4., 4., 115), np.linspace(4., 6.5, 16)[1:], np.linspace(6.5, 34., 21)[1:]]
    sx, sz = np.meshgrid(k, k[::-1])
    return k, np.stack((sx, bed(sx, sz), sz), axis=-1)


def sand_surface(x, z):
    """按沙地三角面的对角线和重心坐标求高度。网格的第二轴指向负 Z。"""
    k, p = sand_grid()

    def cell(a):
        i = np.clip(np.searchsorted(k, a)-1, 0, len(k)-2)
        return i, (a-k[i])/(k[i+1]-k[i])

    i, u = cell(x)
    j, v = cell(-z)
    a, b, c, d = p[j, i, 1], p[j, i+1, 1], p[j+1, i, 1], p[j+1, i+1, 1]
    return np.where(u+v <= 1., a*(1.-u-v)+b*u+c*v, d*(u+v-1.)+b*(1.-v)+c*(1.-u))


SAND_TEXTURE = 2048


def sand_axis(k, center):
    """用沙地顶点的 UV 作为插值结点。中部沙沟按近景尺度分配采样密度。"""
    # 在全岩架上积分纹素密度。两端各留半个纹素，避免双线性过滤跨边取样。
    density = .14+.86*(1.-smooth(1.25, 2.55, abs(k-center)))
    density *= 1.-.61*smooth(6.8, 10., abs(k))
    density *= 1.-.84*smooth(11., 22., abs(k))
    lengths = np.diff(k)*.5*(density[1:]+density[:-1])
    curve = np.r_[0., np.cumsum(lengths)]
    return (.5+(SAND_TEXTURE-1)*curve/curve[-1])/SAND_TEXTURE


@lru_cache(maxsize=1)
def sand_uv():
    k, _ = sand_grid()
    return sand_axis(k, .12), sand_axis(k, -1.90)


def sand_centres(size):
    """按实际三角面的 UV 反求纹素中心。边缘保留无实体投影的延伸区。"""
    k, _ = sand_grid()
    uv = (np.arange(size)+.5)/size
    return tuple(np.interp(uv, curve, k) for curve in sand_uv())


def sand_sample(values, u, v):
    """等距沉积图按沙沟 UV 重采样。保持砾石、海星和草根周围的接触位置。"""
    def weights(x):
        x = np.clip(x*len(values)-.5, 0., len(values)-1.000001)
        i = x.astype(int)
        return i, x-i
    i, a = weights(u)
    j, b = weights(v)
    rows = values[:, i]*(1.-a)+values[:, i+1]*a
    return rows[j]*(1.-b[:, None])+rows[j+1]*b[:, None]


def seafloor(m):
    k, p = sand_grid()
    uv = np.stack(np.meshgrid(*sand_uv()), axis=-1)
    v, u = np.gradient(p, axis=(0, 1))
    m.add("silt", p, unit(np.cross(u, v)), uv, grid(len(k), len(k)))


def boulders():
    """破碎岩唇沿母岩的走向延伸。小型伴岩留在灯束和沙沟外侧。"""
    rng = np.random.default_rng(SEED)
    # 灯塔和标尺立在两侧的岩肩，探头留在水流里。
    for block in ((-2.93,-1.77, .94, 1.62,.69, .52), (-3.48,-1.53, .73,1.06,.82,.17),
                  (-2.49,-1.45,.78,.80,.56,-.21), (-2.79,-1.96,.42,1.86,.56, .11),
                  (2.76, .83,.82,1.04,.62,-.64), (2.91, .35,.59,.61,.72, .24),
                  (2.53,1.27,.69,.57,.51,.44), (2.62,.91,.37,1.24,.43, .33),
                  (.56,3.67,.65,.28,.45,-.52), (-.29,3.22,.45,.19,.31, .28)):
        yield block, 11
    for i, block in enumerate(OUTCROPS):
        x, z, w, h, d, yaw = block
        yield block, 14 if i < 8 else 10 if i < 15 or i >= 22 else 8
        if i >= 24:
            continue
        for _ in range(4 if i < 15 else 2):
            theta = rng.uniform(0., 6.28)
            dx, dz = np.cos(theta)*w, np.sin(theta)*d
            px = x+dx*np.cos(yaw)-dz*np.sin(yaw)
            pz = z+dx*np.sin(yaw)+dz*np.cos(yaw)
            if abs(px) < 3.34 and -2.69 < pz < 1.83:
                continue
            size = rng.uniform(.31, .69)
            yield (px, pz, w*size, h*rng.uniform(.23, .77), d*size, yaw+rng.normal(0, .36)), 6 if i < 15 else 4
    # 岩架两侧的崩积块打断远处的直崖，留出中央沙槽和侧湾校准视线。
    for block in ((-2.68,-6.71,1.45,.65,1.08,-.53), (-1.93,-7.21,1.69,.74,.67,.32),
                  (-.64,-7.78,1.26,.89,.69,-.38), (.81,-7.12,1.55,.84,.63,.55),
                  (1.73,-7.01,1.39,1.02,1.17,.24), (3.78,-5.96,1.57,1.55,1.15,.32),
                  (5.45,-5.15,1.28,2.39,1.21,-.48), (5.81,-1.85,1.28,2.23,1.38,-.63),
                  (6.53,-.67,1.09,2.65,1.36,.71), (6.11,1.54,1.75,1.87,1.16,.45),
                  (-7.31,.46,1.46,2.11,1.16,-.49), (-5.41,2.38,1.29,.95,.93,-.33)):
        yield block, 8


def stone(m, rng, block, cells):
    """以二十个倾斜切面定形，在同一物体空间内侵蚀层面与斜向节理。"""
    x, z, w, h, d, yaw = block
    direction, seam, uv, faces = cube_charts(cells)
    phase = rng.uniform(-np.pi, np.pi, 5)
    planes = unit(rng.normal(size=(20, 3)))
    planes /= rng.uniform(.72, 1.15, (20, 1))
    power = rng.uniform(2.25, 3.95)
    envelope = np.sum(abs(direction)**power, axis=1)**(1./power)
    radial = 1./np.maximum(envelope, (direction @ planes.T).max(axis=1))
    u, v, t = (direction*radial[:, None]).T
    joint = v+.26*u-.17*t+.054*np.sin(5.*u+phase[0])
    layer = 8.7*joint+phase[1]+.41*np.cos(6.*t+phase[2])
    notch = np.exp(-18.*(u-.33*t+.27*v+.22*phase[3])**2)
    ledge = smooth(.06, .59, np.cos(layer))*(.58+.42*np.sin(3.1*t+phase[4]))
    r = 1.-.13*notch+.062*np.sin(3.7*u+2.9*t+phase[0])+.09*ledge
    r += .046*np.cos(7.5*u-3.1*t+phase[2])*np.sin(8.2*v+phase[4])+.018*np.sin(14.*joint+11.*t)
    local = np.column_stack((u*r+.14*v, v*r-.14*u+.08*t, t*r+.09*v))
    c, s = np.cos(yaw), np.sin(yaw)
    ground = sand_surface(x, z) if max(w, h, d) < .20 else bed(x, z)
    p = (local*(w, h, d)) @ np.stack((c*X+s*Z, Y, c*Z-s*X)) + [x, ground-.055*h, z]
    # 按露出表面的宽度和起伏调整粒径。纹理随岩体偏转。
    scale = (.63*np.array([w, d])+.37*h)/1.84
    tex = uv*scale+rng.random(2)
    surface(m, "basalt", p[seam], tex, faces, seam)


def fragments():
    """几何与沙地贴图共用同一组潮沟沉积点。"""
    rng = np.random.default_rng(SEED+5)
    for _ in range(46):
        cx, cz = rng.uniform(-4.4, 4.1), rng.uniform(-3.2, 3.35)
        for i in range(10):
            x, z = rng.normal(cx, .29), rng.normal(cz, .19)
            if any(max(abs(x-px), abs(z-pz)) < .5*w+.065 for px, pz, w in FOOTINGS):
                continue
            yaw = rng.uniform(-np.pi, np.pi)
            if i < 6:
                w = .018+.16*rng.random()**3
                # 近景保留岩唇和节理的轮廓，按粒径分配细分。
                close = -.4 < z < 4.4 and abs(x) < 2.65
                cells = (6 if w > .085 else 4 if w > .038 else 3) if close else (4 if w > .10 else 2)
                yield (x, z, w, w*rng.uniform(.33, .76), w*.66, yaw), cells
                continue
            size = rng.uniform(.026, .076)
            yield (x, z, size, 0., size, yaw), 0


def rubble(m):
    """砾石半埋于沙地，扇贝表面有放射状的壳肋。"""
    rng = np.random.default_rng(SEED+11)
    for block, cells in fragments():
        if cells:
            stone(m, rng, block, cells)
        else:
            x, z, size, _, _, yaw = block
            t = np.linspace(-1., 1., 23)
            v = np.array([.06, .21, .48, .72, .91, 1., 1.015])[:, None]
            r = v*(.9+.058*np.cos(7.*np.pi*t))
            a = yaw+.74*t
            y = .28*(1.-t*t)*np.sin(v*2.95)+.057*np.cos(7.*np.pi*t)*v-.048
            y[-1] = -.086
            u, w = x+size*r*np.cos(a), z+size*r*np.sin(a)
            p = np.stack((u, sand_surface(u, w)+size*y, w), axis=2)
            uv = np.stack(np.broadcast_arrays((t+1.)*.5, v), axis=2)
            patch(m, "nacre", p, uv)


def above_sand(triangles):
    """取三角形投影覆盖的全部沙地单元，给出保守的可见性判定。"""
    k, bed_grid = sand_grid()
    v = triangles[..., [0, 2]]*[1., -1.]
    first = np.clip(np.searchsorted(k, v.min(1))-1, 0, len(k)-2)
    last = np.clip(np.searchsorted(k, v.max(1)), 1, len(k)-1)
    lowest = np.full(len(v), np.inf)
    # 各单元内的高度是三个角点的凸组合。每行按公共跨度分组，
    # 同时查询四周的角点，从而覆盖斜坡与三角形内部的凹槽。
    spans = last-first
    for width, depth in np.unique(spans, axis=0):
        group = (spans == [width, depth]).all(axis=1)
        a, b = first[group].T
        x = a[:, None, None]+np.arange(width+1)[None, :, None]
        z = b[:, None, None]+np.arange(depth+1)
        lowest[group] = bed_grid[z, x, 1].min(axis=(1, 2))
    return triangles[..., 1].max(1) >= lowest-.002


def trim_buried_stone(m):
    """岩面法线已由整块石头算好。只移除完全埋入沙底的面。"""
    complete = m.parts.pop("basalt")
    for p, n, uv, faces in complete:
        shown = faces[above_sand(p[faces])]
        if len(shown):
            used, indices = np.unique(shown, return_inverse=True)
            m.add("basalt", p[used], n[used], uv[used], indices)


def reef_height(m):
    """按米分桶投影，直接在三角面上插值，避免群落在斜坡上悬空。"""
    tri = np.concatenate([p[f] for label, p, _, _, f in m.batches() if label in ("silt", "basalt")])
    p, q, r = tri.transpose(1, 0, 2)
    u, v = q-p, r-p
    det = u[:, 0]*v[:, 2]-u[:, 2]*v[:, 0]
    lo, hi = tri.min(axis=1), tri.max(axis=1)

    @lru_cache(maxsize=128)
    def bucket(i, j):
        return np.flatnonzero((det < -1.e-10) & (hi[:, 0] >= i) & (hi[:, 2] >= j)
                              & (lo[:, 0] <= i+1) & (lo[:, 2] <= j+1))

    def at(x, z):
        k = bucket(int(np.floor(x)), int(np.floor(z)))
        dx, dz = x-p[k, 0], z-p[k, 2]
        a = (dx*v[k, 2]-dz*v[k, 0])/det[k]
        b = (dz*u[k, 0]-dx*u[k, 2])/det[k]
        y = p[k, 1]+a*u[k, 1]+b*v[k, 1]
        return np.array([x, y[(a >= -1.e-8) & (b >= -1.e-8) & (a+b <= 1.00000001)].max(), z])
    return at


def benthic_maps(rgb, height, rough, occlusion, strength):
    """切向法线和线性的遮蔽、粗糙度、金属度通道。"""
    du = np.roll(height, 1, 1)-np.roll(height, -1, 1)
    dv = np.roll(height, 1, 0)-np.roll(height, -1, 0)
    normal = unit(np.stack((du*strength, dv*strength, np.ones_like(du)), axis=-1))
    orm = np.stack((np.clip(occlusion, .15, 1.), np.clip(rough, .24, .99), np.zeros_like(rough)), axis=-1)
    return rgb, (1.+normal)*127.5, orm*255.


def footprints(size):
    """烘入静态接触遮蔽和沉积范围，直射光与可动投影仍由渲染器计算。"""
    image = Image.new("L", (size, size))
    draw = ImageDraw.Draw(image)
    scale = size*SAND_SCALE/SAND_SPAN
    for (x, z, w, h, d, yaw), _ in boulders():
        c, s = np.cos(yaw), np.sin(yaw)
        t = angles(24)
        u, v = .86*w*np.cos(t), .84*d*np.sin(t)
        points = np.stack([x+c*u-s*v, -(z+s*u+c*v)], axis=1)*scale+size*.5
        draw.polygon(list(map(tuple, points)), fill=255)
    for x, z, span in FOOTINGS:
        cx, cy = .5*size+x*scale, .5*size-z*scale
        r = span*scale*.486
        draw.ellipse((cx-r, cy-r, cx+r, cy+r), fill=255)
    near, far = [np.asarray(image.filter(ImageFilter.GaussianBlur(s*scale)), float)/255. for s in (.055, .30)]
    small = Image.new("L", (size, size))
    brush = ImageDraw.Draw(small)
    for (x, z, w, _, d, yaw), cells in fragments():
        if cells:
            u, v = w*np.cos(angles(12)), d*np.sin(angles(12))
            c, s = np.cos(yaw), np.sin(yaw)
            points = np.stack([x+c*u-s*v, -(z+s*u+c*v)], axis=1)*scale+size*.5
            brush.polygon(list(map(tuple, points)), fill=255)
        else:
            cx, cy, r = .5*size+(x+.49*w*np.cos(yaw))*scale, .5*size-(z+.49*w*np.sin(yaw))*scale, .44*w*scale
            brush.ellipse((cx-r, cy-r, cx+r, cy+r), fill=160)
    # 只压暗扎根处和五腕下方的细砂。叶片运动和投影留给实时光照。
    for x, z, height, _ in meadow_sites():
        cx, cy, r = .5*size+x*scale, .5*size-z*scale, (.027+.084*height)*scale
        brush.ellipse((cx-r, cy-.81*r, cx+r, cy+.81*r), fill=167)
    for x, z, radius, yaw in STARS:
        a = angles(60)
        r = .95*radius*(.32+.68*(.5+.5*np.cos(5.*a))**3)
        points = np.stack((x+r*np.cos(a+yaw), -z-r*np.sin(a+yaw)), axis=1)*scale+size*.5
        brush.polygon(list(map(tuple, points)), fill=222)
    contact = np.asarray(small.filter(ImageFilter.GaussianBlur(.019*scale)), float)/255.
    return near, far, contact


def shell_hash(size, fringe, trough):
    """破碎贝壳的弧边、细砾和生物潜穴共用一张高度场，低处的粒径较大。"""
    rng = np.random.default_rng(SEED+25)
    colors = np.zeros((size, size, 3), dtype=np.float32)
    relief = np.zeros((size, size), dtype=np.float32)
    hole = np.zeros_like(relief)
    # 深色重砂沿沙脊的背流面沉积，碎片在岩缘和低洼处成簇。
    y, x = np.indices((13, 13))-6
    sites = rng.integers(8, size-8, (13800, 2))
    for i, j in sites:
        deposit = .17+.54*trough[i, j]+.32*fringe[i, j]
        if rng.random() > deposit:
            continue
        a = rng.uniform(0., 2.*np.pi)
        c, s = np.cos(a), np.sin(a)
        width = rng.uniform(.74, 2.34)
        u, v = (x*c-y*s)/width, (x*s+y*c)/width
        patch_y, patch_x = slice(i-6, i+7), slice(j-6, j+7)
        t = rng.random()
        if t < .085:
            r = np.hypot(u, v*1.21)
            rim = np.exp(-6.*(r-1.1)**2)
            pore = 1.-smooth(.13, .79, r)
            colors[patch_y, patch_x] += (13.*rim-103.*pore)[..., None]
            relief[patch_y, patch_x] += .091*rim-.27*pore
            hole[patch_y, patch_x] += pore
            continue
        if t < .41:
            r = np.hypot(u, (v+.39*u*u)*1.8)
            tint = [53., 59., 72.] if t < .33 else [32., -14., -24.]
        else:
            r = np.hypot(u, v*rng.uniform(1.1, 2.3))
            tint = [-69., -63., -54.]
        grain = 1.-smooth(.49, 1.05, r)
        colors[patch_y, patch_x] += grain[..., None]*tint
        relief[patch_y, patch_x] += (.12+.033*width)*grain
    return colors, relief, hole


def sand_maps():
    """沙沟和外侧岩架共用连续图。沙脊亮面、细砂与汇聚在低处的暗砾独立生成。"""
    size = SAND_TEXTURE
    rng = np.random.default_rng(SEED+1)
    sx, sy = sand_centres(size)
    u, v = .5+sx*SAND_SCALE/SAND_SPAN, .5+sy*SAND_SCALE/SAND_SPAN
    x, y = sx[None, :], sy[:, None]

    # 细砂按米重复。近景的阴影只投射一次，在投影范围外平滑消失。
    def noise(cells):
        return sand_sample(value_noise(rng, size, cells), u % 1., v % 1.)

    a, b, c, d = (noise(k) for k in (13, 37, 183, 411))
    grain = rng.normal(size=(size, size))
    reach = np.maximum(abs(x), abs(y))
    field = 1.-smooth(6.28, 6.91, reach)
    near, far, contact = (field*sand_sample(layer, u, v) for layer in footprints(size))
    phase, amplitude = sand_wave(x, -y)
    amplitude *= (1.-smooth(5., 9., reach))*(1.-.64*near)
    crest = (phase+.16*phase**2)*amplitude
    trough = smooth(.16, .93, -phase)*amplitude
    grit, relief, pore = shell_hash(size, far, trough)
    ash = smooth(1.31, 2.25, c+.61*d+.72*trough+.18*b)
    shell = smooth(1.95, 3.2, grain+.62*d)
    drift = smooth(-1.5, 1.4, .7*a+.33*b+far)
    tone = 6.*a+4.*b+4.*c+5.*d+5.*grain+14.*crest-9.*trough+44.*shell-39.*ash-25.*far-37.*contact
    tone -= 36.*smooth(5., 10., reach)
    rgb = [247, 212, 154]+tone[..., None]+drift[..., None]*[-17., -20., -13.]+grit
    height = .31*crest+.036*grain+.056*c+.027*d-.071*ash+.081*shell+relief
    rough = .78+.064*d+.044*trough-.15*shell
    occlusion = 1.-.56*near-.34*far-.08*trough-.17*ash-.55*contact-.55*pore
    # 近处保留钙质颗粒的粗糙度。远处限制沙波在拉伸纹素上的法线强度。
    footprint = np.sqrt(np.gradient(sy)[:, None]*np.gradient(sx)[None, :])
    strength = np.clip(.009/footprint, .38, 1.68)
    return benthic_maps(rgb, height, rough, occlusion, strength)


def basalt_maps():
    """石灰脉、层间裂隙、孔洞和附生钙藻共用空间频率。"""
    size = 768
    rng = np.random.default_rng(SEED+2)
    y, x = np.indices((size, size))/size
    a, b, c, d, e = [value_noise(rng, size, k) for k in (4, 10, 28, 78, 172)]
    grain = rng.normal(size=x.shape)
    joint = np.sin(np.pi*(3*x+7*y)+.78*a+.23*b+.09*c+.046*d)
    strata = 1.-smooth(.006, .172, abs(joint))
    split = 1.-smooth(.013, .144, abs(a+.53*b+.09*c+.038*d+.015*e))
    seam = np.maximum(strata*smooth(-1., .64, c+.44*b), split)
    vein = 1.-smooth(.015, .118, abs(c+.15*d+.03*e-.74*a))
    pores = smooth(1.29, 2.14, e+.4*grain+.41*d)
    lichen = smooth(.74, 1.77, b+.61*a+.32*d+.22*grain)
    algae = smooth(.24, 1.57, -b+.61*a+.31*c+.24*grain)
    tone = 13*a+10*b+8*c+8*d+5*e+7*grain+23*vein-37*seam-22*pores
    # 珊瑚藻集中在孔隙和潮湿斜面，沉积边缘有窄的浅色钙化带。
    fleck = smooth(.76, 1.82, d+.49*c+.33*e+.16*grain)
    rim = (1.-smooth(.018, .13, abs(lichen-.54)))*smooth(-.22, .87, e)
    rgb = [77, 97, 131]+.73*tone[..., None]+(lichen*(.73+.33*fleck))[..., None]*[75., 24., 25.]
    rgb += algae[..., None]*[-23., 48., -19.]+rim[..., None]*[54., 29., 21.]+fleck[..., None]*[16., 14., 11.]
    height = .29*b+.21*c+.16*d+.055*e+.032*grain-.088*pores-.16*seam+.034*vein
    rough = .77+.09*d+.073*pores-.1*algae
    return benthic_maps(rgb, height, rough, 1.-.54*seam-.31*pores, 1.29)

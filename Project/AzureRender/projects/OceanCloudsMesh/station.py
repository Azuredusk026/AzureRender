"""生成 07 号海底观测站与单节锚链。长度单位为米，Y 轴向上。"""
import argparse
import base64
import hashlib
import io
import json
from pathlib import Path

import numpy as np
from PIL import Image


VERSION = "OceanCloudsMesh station 1"
SEED = 170023
X, Y, Z = np.eye(3)
LAMP = np.array([-2.4, -7.8, -1.6])
PILLARS = ((.8, -.5, .14), (2.6, .9, .12))
EYE = np.array([0., -10.25, 0.])
CALIBRATION = np.array([12., -10., 5.])


def unit(v):
    return v / np.maximum(1.e-12, np.linalg.norm(v, axis=-1, keepdims=True))


def axes(direction):
    a = unit(direction)
    b = unit(np.cross(Y if abs(a[1]) < .95 else Z, a))
    return b, np.cross(a, b)


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0., 1.)
    return t*t*(3. - 2.*t)


def angles(count, closed=False):
    return np.linspace(0., 2*np.pi, count+int(closed), endpoint=closed)


def grid(rows, columns):
    root = np.arange(rows*columns).reshape(rows, columns)[:-1, :-1].reshape(-1, 1)
    return (root + [0, 1, columns, columns, 1, columns+1]).reshape(-1, 3)


def accumulated(vectors, faces, count):
    result = np.zeros((count, 3))
    for indices in faces.T:
        np.add.at(result, indices, vectors)
    return result


def tangents(p, n, uv, faces):
    """逐片求 UV 导数。每个柱面在经线处分开顶点。"""
    a, b, c = faces.T
    p1, p2 = p[b]-p[a], p[c]-p[a]
    u1, v1 = (uv[b]-uv[a]).T
    u2, v2 = (uv[c]-uv[a]).T
    determinant = u1*v2 - v1*u2
    if np.any(abs(determinant) < 1.e-12):
        raise ValueError("存在退化的纹理三角形")
    u = accumulated((v2[:, None]*p1-v1[:, None]*p2)/determinant[:, None], faces, len(p))
    v = accumulated((u1[:, None]*p2-u2[:, None]*p1)/determinant[:, None], faces, len(p))
    t = unit(u-n*np.sum(u*n, axis=1, keepdims=True))
    w = np.where(np.sum(np.cross(n, t)*v, axis=1) < 0., -1., 1.)
    return np.column_stack((t, w))


class Model:
    """按材质合并三角形，保留图表边界与几何法线。"""

    def __init__(self):
        self.parts = {}

    def add(self, mat, p, n, uv, indices):
        self.parts.setdefault(mat, []).append((
            np.reshape(p, (-1, 3)), np.reshape(n, (-1, 3)),
            np.reshape(uv, (-1, 2)), np.reshape(indices, (-1, 3))))

    def batches(self):
        for mat, segments in self.parts.items():
            pos, normal, tex, triangles = zip(*segments)
            start = np.cumsum([0]+[len(part) for part in pos[:-1]])
            faces = np.concatenate([t+i for i, t in zip(start, triangles)])
            yield mat, np.concatenate(pos), np.concatenate(normal), np.concatenate(tex), faces

    def cylinder(self, mat, start, end, radius, count=12, *, tip=None, bevel=0., caps=True):
        """在两端点之间作直柱、锥台或带倒角的压环。"""
        a, b = np.asarray(start), np.asarray(end)
        length = np.linalg.norm(b-a)
        axis = (b-a)/length
        r = radius if tip is None else tip
        u, v = axes(axis)
        t = angles(count, True)
        circle = np.outer(np.cos(t), u)+np.outer(np.sin(t), v)
        offset = np.array([a @ u, a @ axis])
        if bevel:
            e = min(.45*length, bevel, .4*min(radius, r))
            sections = [(0., radius-e), (e, radius), (length-e, r), (length, r-e)]
        else:
            sections = [(0., radius), (length, r)]
        h, rad = np.asarray(sections).T
        normal = unit(circle - ((r-radius)/length)*axis)
        n = np.tile(normal, (len(h), 1, 1))
        if bevel:
            n[0], n[-1] = unit(circle-axis), unit(circle+axis)
        p = a + np.outer(h, axis)[:, None, :] + rad[:, None, None]*circle
        uv = np.stack(np.meshgrid(t*max(radius, r), h), axis=-1)
        self.add(mat, p, n, uv+offset, grid(len(h), len(t)))
        if caps:
            cap = np.column_stack((np.zeros(count-2, int), np.arange(1, count-1), np.arange(2, count)))
            for idx, sign in ((0, -1), (-1, 1)):
                self.add(mat, p[idx, :-1], np.tile(sign*axis, (count, 1)),
                         p[idx, :-1] @ np.stack([u, v]).T, cap[:, ::sign])

    def box(self, mat, center, size, basis=(X, Y, Z), bevel=0.):
        half = np.asarray(size)*.5
        inset = min(bevel, .45*min(half))
        sides = np.asarray(basis)

        def plate(normal, points):
            a, b, c = points[:3]
            n = unit(normal)
            if np.dot(np.cross(b-a, c-a), n) < 0.:
                points = points[::-1]
            world = center + np.asarray(points) @ sides
            n = n @ sides
            faces = [[0, 1, 2], [0, 2, 3]] if len(points) == 4 else [[0, 1, 2]]
            self.add(mat, world, np.tile(n, (len(points), 1)), world @ np.stack(axes(n)).T, faces)

        for i, axis in enumerate(np.eye(3)):
            j, k = (i+1) % 3, (i+2) % 3
            u, v, w = np.eye(3)[[j, k, i]]
            for sign in (-1, 1):
                mid = sign*half[i]*axis
                q, r = (half[j]-inset)*u, (half[k]-inset)*v
                plate(sign*axis, [mid-q-r, mid+q-r, mid+q+r, mid-q+r])
                if inset:
                    for other in (-1, 1):
                        corner = sign*half[j]*u+other*half[k]*v
                        du, dv = corner-sign*inset*u, corner-other*inset*v
                        extent = (half[i]-inset)*w
                        plate(sign*u+other*v, [du-extent, dv-extent, dv+extent, du+extent])
        if inset:
            for corner in np.ndindex(2, 2, 2):
                direction = 2*np.array(corner)-1
                plate(direction, direction*(half-inset*np.eye(3)))

    def tube(self, mat, centers, radii, count=8, *, plane=None, period=1.):
        """顺曲线铺设软管。闭环的首末切线共用同一相邻点。"""
        centers = np.asarray(centers)
        axis = np.gradient(centers, axis=0)
        if np.allclose(centers[0], centers[-1]):
            axis[0] = axis[-1] = centers[1]-centers[-2]
        axis = unit(axis)
        if plane is None:
            u = [axes(axis[0])[0]]
            for d in axis[1:]:
                u.append(unit(u[-1]-np.dot(u[-1], d)*d))
            u = np.array(u)
        else:
            u = np.broadcast_to(plane, centers.shape)
        v = np.cross(axis, u)
        t = angles(count, True)[:, None]
        n = np.cos(t)*u[:, None, :]+np.sin(t)*v[:, None, :]
        p = centers[:, None, :] + np.asarray(radii).reshape(-1, 1, 1)*n
        s = np.cumsum([0., *np.linalg.norm(np.diff(centers, axis=0), axis=1)])
        uv = np.stack(np.meshgrid(t.ravel()/(2*np.pi), s/period), axis=-1)
        self.add(mat, p, n, uv, grid(len(s), count+1))

    def ring(self, mat, origin, normal, radius, rod, count=20):
        u, v = axes(normal)
        t = angles(count, True)
        self.tube(mat, origin + radius*(np.outer(np.cos(t), u)+np.outer(np.sin(t), v)),
                  rod, plane=normal, period=2*np.pi*radius)

    def cable(self, mat, radius, a, b, c, d):
        t = np.linspace(0., 1., 21)[:, None]
        q = 1.-t
        self.tube(mat, q**3*a + 3*q*q*t*b + 3*t*t*q*c + t**3*d, radius)


def chain():
    """圆钢直径 40 毫米。相邻链环平面正交，拉直节距为 240 毫米。"""
    model = Model()
    t = np.linspace(0., np.pi, 13)
    arc = .075*np.outer(np.cos(t), X)+np.outer(.065+.075*np.sin(t), Y)
    # 焊缝留在直边，承力的两个弧顶保持圆截面。
    seam = [[-.075, y, 0.] for y in [.018, .007, .003, -.003, -.007, -.018]]
    centers = np.vstack((arc, seam, -arc, arc[0]))
    radius = np.full(len(centers), .02)
    radius[15:17] += .0018
    perimeter = np.sum(np.linalg.norm(np.diff(centers, axis=0), axis=1))
    model.tube("mooring", centers, radius, 12, plane=Z, period=perimeter/3.)
    return model


def foot(m, x, z, diameter):
    """带绝缘圈和六角螺栓的压载基座。"""
    center = np.array([x, -10.92, z])
    m.box("ballast", center-.32*Y, (diameter+.17, .62, diameter+.17), bevel=.047)
    m.cylinder("graphite", center-.02*Y, center+.04*Y, .5*diameter, 20)
    m.cylinder("alloy", center+.04*Y, center+.11*Y, .485*diameter, 20, bevel=.012)
    for angle in angles(6):
        bolt = center+.4*diameter*(np.cos(angle)*X+np.sin(angle)*Z)
        m.cylinder("graphite", bolt+.11*Y, bolt+.148*Y, .032, 6)


def mooring(m):
    foot(m, 0, 0, .96)
    m.cylinder("yellow", EYE-.56*Y, EYE-.30*Y, .32, 20, tip=.225, bevel=.014)
    m.cylinder("graphite", EYE-.35*Y, EYE-.29*Y, .268, 20, bevel=.01)
    m.cylinder("alloy", EYE-.30*Y, EYE-.12*Y, .16, 20, tip=.075, bevel=.018)
    m.cylinder("graphite", EYE-.16*Y, EYE-.097*Y, .083, 16)
    m.ring("alloy", EYE, Z, .11, .025, 28)
    for x in (-.25, .25):
        m.box("oxide", (x, -11.06, .569), (.18, .09, .026))


def floodlight(m):
    """广角防护罩的最后一片玻璃退入出光点后方，给内置摆镜留出扫角。"""
    d = unit(np.array([1., -.32, .42]))
    u, v = axes(d)
    pivot = LAMP-.44*d
    base = np.array([pivot[0], -10.82, pivot[2]])
    foot(m, base[0], base[2], .8)
    m.cylinder("yellow", base, pivot-.43*Y, .17, 20, tip=.112)
    m.cylinder("graphite", pivot-.5*Y, pivot-.36*Y, .181, 20, bevel=.016)
    m.box("yellow", pivot-.37*Y, (.8, .10, .22), (u, Y, np.cross(u, Y)), .019)
    for side in (-1, 1):
        p = pivot+side*.346*u
        m.cylinder("yellow", p-.405*Y, p, .075)
        m.cylinder("alloy", p-side*.1*u, p+side*.08*u, .114, 16, bevel=.013)
        m.cylinder("graphite", p+side*.075*u, p+side*.105*u, .061, 8)
    m.cylinder("yellow", LAMP-.78*d, LAMP-.32*d, .223, 24, tip=.262, bevel=.028)
    for s in np.linspace(.55, .75, 6):
        m.cylinder("graphite", LAMP-s*d, LAMP-(s-.019)*d, .256, 24, bevel=.004)
    m.cylinder("alloy", LAMP-.81*d, LAMP-.778*d, .189, 20, bevel=.01)
    m.cylinder("graphite", LAMP-.34*d, LAMP-.095*d, .262, 32, tip=.316)
    m.cylinder("yellow", LAMP-.143*d, LAMP-.08*d, .331, 32, bevel=.012)
    m.cylinder("alloy", LAMP-.099*d, LAMP-.065*d, .303, 32, bevel=.006)
    m.cylinder("graphite", LAMP-.07*d, LAMP-.056*d, .269, 32)
    m.cylinder("lens", LAMP-.058*d, LAMP-.048*d, .095, 20)
    for angle in angles(8):
        radial = u*np.cos(angle)+v*np.sin(angle)
        eye = LAMP + .181*radial
        m.cylinder("alloy", eye-.065*d, eye-.045*d, .068, 14)
        m.cylinder("lens", eye-.046*d, eye-.040*d, .056, 14)
        bolt = LAMP + .287*radial
        m.cylinder("graphite", bolt-.069*d, bolt-.046*d, .012, 6)
    m.cable("graphite", .031, LAMP-.79*d, pivot-1.48*d-.13*Y, pivot-.8*d-1.7*Y,
            pivot-1.22*Y)
    for h in (.18, 1.78, 2.23):
        m.cylinder("alloy", base+h*Y, base+(h+.053)*Y, .174-.018*h, 16)


def vessel(m, x, z, y, height, radius):
    """两端收口的压力壳、绝缘垫、抱箍和水密接头。"""
    low, high = np.array([x, y, z]), np.array([x, y+height, z])
    m.cylinder("ceramic", low, high, radius, 20)
    for p, d in ((low, -Y), (high, Y)):
        m.cylinder("alloy", p, p+radius*.65*d, radius, 20, tip=.48*radius, bevel=.025)
        m.cylinder("graphite", p, p+radius*.95*d, .25*radius)
        m.cylinder("yellow", p, p+.12*radius*d, 1.05*radius, 20)
        strap = p-.57*radius*d
        m.cylinder("graphite", strap-.045*d, strap+.045*d, radius+.011, 20)
        m.cylinder("alloy", strap-.026*d, strap+.026*d, radius+.018, 20)


def nameplate(m, center, scale, right=X):
    """深色铭牌和金属嵌字沿仪器架正面排列。"""
    front = np.cross(right, Y)
    basis = (right, Y, front)

    def bar(mat, x, y, z, width, height, depth):
        m.box(mat, center+scale*(x*right+y*Y+z*front),
              scale*np.array([width, height, depth]), basis)

    bar("yellow", 0., 0., 0., .85, .48, .064)
    bar("graphite", 0., 0., .035, .8, .43, .025)
    for x in (-.36, .36):
        for y in (-.175, .175):
            b = center+scale*(x*right+y*Y+.04*front)
            m.cylinder("alloy", b, b+.016*scale*front, .016*scale, 6)
    for y in (-.138, .138):
        bar("ceramic", -.134, y, .05, .203, .043, .018)
    for x in (-.214, -.054):
        bar("ceramic", x, 0, .05, .043, .232, .018)
    bar("ceramic", .128, .138, .05, .201, .043, .018)
    # 斜笔画与横笔画共面且边界相接。
    points = [(x*right+y*Y+.059*front)*scale+center
              for x, y in ((.176, .1165), (.071, -.1595), (.124, -.1595), (.229, .1165))]
    m.add("ceramic", points, np.tile(front, (4, 1)), np.zeros((4, 2)), [[0, 1, 2], [0, 2, 3]])


def instruments(m):
    """左侧系留电源与水听器。右侧为双柱仪器架和采水器。"""
    a = np.array([-3.65, -10.88, -1.37])
    b = np.array([-1.95, -10.88, -.88])
    s = unit(b-a)
    front = np.cross(s, Y)
    for p in (a, b):
        foot(m, p[0], p[2], .55)
        m.cylinder("yellow", p, p+2.14*Y, .077, 16)
        m.cylinder("alloy", p+2.05*Y, p+2.19*Y, .097, 16, bevel=.018)
    for h in (.47, 1.56, 2.03):
        m.cylinder("yellow", a+h*Y, b+h*Y, .064)
    for f, radius in ((.22, .225), (.49, .177), (.74, .148)):
        p = a+f*(b-a)+.22*front
        vessel(m, p[0], p[2], -10.51, 1.29, radius)
        for h in (.47, 1.56):
            pin = p+h*Y
            m.cylinder("alloy", pin-.25*front, pin, .058, 8)
        m.cylinder("graphite", p+1.41*Y, p+1.41*Y+.29*front, .035, 8)
        top = p+(1.66+.94*radius)*Y
        m.cable("graphite", .021, top, top+.58*Y, b+1.9*Y-.32*front, b+1.1*Y)
    nameplate(m, .5*(a+b)+.51*front+1.41*Y, 1.02, s)
    for t in range(5):
        m.cylinder("oxide", a+(1.86-.14*t)*Y, a+(1.92-.14*t)*Y, .081)
    m.cylinder("graphite", a+2.15*Y, a+2.85*Y, .035)
    m.cylinder("alloy", a+2.68*Y, a+2.95*Y, .072, 16, bevel=.025)
    m.cable("graphite", .043, b+.24*Y, b+.06*Y+1.15*front,
            EYE-.72*Y-2.05*X+.67*Z, EYE-.65*Y-.43*X)

    p, q = [np.array([x, -7.2, z]) for x, z, _ in PILLARS]
    side = unit(q-p)
    fwd = np.cross(side, Y)
    for (x, z, r), peg in zip(PILLARS, (p, q)):
        foot(m, x, z, .68)
        m.cylinder("yellow", (x, -10.93, z), peg+.1*Y, r, 20)
        for h in (0., .3, 2.88, 3.5):
            m.cylinder("graphite", peg-h*Y, peg-(h+.13)*Y, r+.028, 16, bevel=.012)
            m.cylinder("alloy", peg-(h+.02)*Y, peg-(h+.062)*Y, r+.037, 16)
        m.cylinder("alloy", peg+.07*Y, peg+.17*Y, r+.015, 16, bevel=.018)
        for i in range(4):
            high = peg-(.57+.21*i)*Y
            m.cylinder("oxide" if i % 2 else "ceramic", high-.116*Y, high, r+.005, 20)
    for h in (.11, 3.37):
        m.box("yellow", (p+q)*.5-h*Y, (np.linalg.norm(q-p), .18, .18), (side, Y, fwd), .023)
    for position, direction in ((p, side), (q, -side)):
        for h, step in ((.10, .52), (3.34, -.47)):
            start = position-h*Y
            m.cylinder("yellow", start-step*Y, start+.47*direction, .061)
    for i in range(21):
        y = -10.28+.1*i
        length = .101 if i % 5 == 0 else .053
        m.box("graphite", (2.60+length*.5-.058, y, 1.021), (length, .018, .02))

    # 采样瓶置于光束下缘，倾斜的声学探头越过横梁。
    middle = (p+q)*.5
    cage = middle-2.8*Y-.33*fwd
    for h in (-.52, .48):
        m.ring("yellow", cage+h*Y, Y, .56, .041, 24)
        m.cylinder("alloy", cage+h*Y, cage+h*Y+.038*Y, .46, 24)
    for i, theta in enumerate(angles(10)):
        radial = np.cos(theta)*X+np.sin(theta)*Z
        c = cage+.35*radial
        m.cylinder("ceramic", c-.41*Y, c+.40*Y, .092, 12)
        for h in (-.48, .38):
            m.cylinder("graphite", c+h*Y, c+(h+.093)*Y, .102, 12, bevel=.012)
        if i % 2 == 0:
            m.cylinder("yellow", cage+.55*radial-.56*Y, cage+.55*radial+.51*Y, .022, 8)
    m.cylinder("graphite", cage-.52*Y, cage+.69*Y, .125, 16)
    m.cylinder("yellow", cage+.59*Y, cage+.72*Y, .165, 16)
    for direction in (-1, 1):
        m.cylinder("alloy", cage-.51*Y+direction*.35*side, middle-3.34*Y+direction*.46*side, .045)
    m.cable("graphite", .025, cage+.7*Y, cage+1.52*Y, p-3.24*Y, p-1.73*Y)
    m.cable("graphite", .019, p-.19*Y, p-1.51*Y-.26*fwd, q-1.91*Y-.26*fwd, q-.21*Y)
    m.cable("yellow", .014, p-.21*Y, p-1.41*Y-.26*fwd, q-1.71*Y-.26*fwd, q-.21*Y)
    head = p*.66+q*.34
    m.cylinder("alloy", head-.13*Y, head+.2*Y, .127, 16)
    m.cylinder("yellow", head+.12*Y, head+.31*Y, .212, 20, tip=.255, bevel=.02)
    for t in angles(4):
        n = np.cos(t)*X+np.sin(t)*Z
        origin = head+.22*Y+.121*n
        m.cylinder("graphite", origin, origin+.18*Y+.07*n, .073, 16)
        m.cylinder("alloy", origin+.165*Y+.064*n, origin+.194*Y+.076*n, .057)
    nameplate(m, middle-.14*Y+.107*fwd, .66, side)


def calibration(m):
    """三块同深度的单色标板，标称距离落在朝向相机的表面。"""
    for dist, azimuth in ((2., -20.), (7., 0.), (15., 20.)):
        a = np.deg2rad(azimuth)
        p = CALIBRATION+dist*(X*np.sin(a)-Z*np.cos(a))
        m.box("calibration", p-.01*Z, (.40, .40, .02))
        m.box("alloy", p-.037*Z, (.432, .432, .034))
        m.cylinder("graphite", p-.08*Z, p-.08*Z-1.42*Y, .037, 10)
        m.box("ballast", p-.078*Z-1.24*Y, (.48, .33, .38), bevel=.013)


def bed(x, z):
    """浅层沙床延伸到岩架边缘。检查板所在的侧湾同在岩架上。"""
    d = np.hypot(x*.95, z)
    bay = smooth(7., 10., x)*(1.-smooth(18., 22., x))*(1.-smooth(11., 15., abs(z)))
    ripple = .05*np.sin(1.2*x+.8*z)+.052*np.cos(1.8*z-.71*x)
    undulation = .17*np.sin(.55*x+.23*z)*np.cos(z*.85)+.29*np.sin(1.35*z-x*.27)
    edge = d+.89*np.sin(z*.4)+1.44*np.sin(x*.55)
    return -11.17+.55*ripple+(1.-bay)*(smooth(3., 8., d)*undulation-20.*smooth(9., 26., edge))


def seafloor(m):
    x = np.r_[np.linspace(-33., -8., 15)[:-1], np.linspace(-8., 8., 47), np.linspace(8., 34., 22)[1:]]
    z = np.r_[np.linspace(35., 8., 14)[:-1], np.linspace(8., -8., 47), np.linspace(-8., -34., 16)[1:]]
    sx, sz = np.meshgrid(x, z)
    sy = bed(sx, sz)
    p = np.stack((sx, sy, sz), axis=-1)
    v, u = np.gradient(p, axis=(0, 1))
    n = unit(np.cross(u, v))
    uv = np.stack([.46*sx+.081*sz, -.46*sz+.081*sx], axis=-1)
    m.add("silt", p, n, uv, grid(len(z), len(x)))


def stone(m, rng, center, size, yaw):
    """从倾斜层面切出棱角，侧面与顶面保留不同的纹理投影。"""
    width, height, depth = size
    if width < .20:
        count, layers = 6, [(-.8, .84), (.54, .91), (.89, .66)]
    else:
        count = 10 if width < .72 else 16
        layers = [(-1., .82), (-.43, 1.), (-.11, .94), (.18, .97),
                  (.25, .89), (.68, .92), (.85, .86), (.96, .67)]
    a = angles(count, True)
    hx, hz = np.cos(a), -np.sin(a)
    phase, tilt, slant = rng.uniform(0., 6.28), rng.uniform(-.28, .28), rng.uniform(-.19, .22)
    # 近似方形断面，层间保留同方向的节理。
    power = 3.7+1.3*np.sin(phase*2.)
    r = (abs(hx)**power+abs(hz)**power)**(-1./power)
    r *= 1.+.13*np.cos(3*a+phase) + .06*np.sin(5*a-phase)
    p = []
    for y, scale in layers:
        split = np.sin(6*a+phase+1.73*y)*.058
        dx, dz = hx*r*(scale+split), hz*r*(scale+split)
        h = y+dx*tilt+dz*slant+.049*np.sin(4*a+phase)*scale
        p.append(np.stack((dx+.23*np.cos(phase)*y, h, dz-.16*np.sin(phase)*y), axis=-1))
    p = np.stack(p)*size
    c, s = np.cos(yaw), np.sin(yaw)
    p = center+p @ np.stack([c*X+s*Z, Y, c*Z-s*X])
    idx = grid(len(layers), count+1)
    vertices = p.reshape(-1, 3)
    b, c, d = vertices[idx].transpose(1, 0, 2)
    face = unit(np.cross(c-b, d-b))
    n = accumulated(face, idx, len(vertices)).reshape(p.shape)
    n[:, 0] += n[:, -1]
    n[:, -1] = n[:, 0]
    n = unit(n)
    distance = np.r_[0., np.cumsum(np.linalg.norm(np.diff(p[1], axis=0), axis=1))]
    uv = np.stack(np.meshgrid(distance, np.array(layers)[:, 0]*height), axis=-1)
    uv = (uv+np.asarray(center)[:2]) / max(1.2, width*.9)
    # 深凹节理需要硬边，避免相邻岩面共用背向的插值法线。
    hard = (np.sum(n.reshape(-1, 3)[idx]*face[:, None, :], axis=2) < .1).any(axis=1)
    if hard.any():
        m.add("basalt", vertices[idx[hard]], np.repeat(face[hard], 3, axis=0),
              uv.reshape(-1, 2)[idx[hard]], np.arange(hard.sum()*3))
    m.add("basalt", p, n, uv, idx[~hard])
    # 弯曲的帽面在每块岩石中心汇合。
    cap = np.vstack((p[-1, :-1].mean(axis=0)+.083*height*Y, p[-1, :-1]))
    cap_faces = np.column_stack((np.zeros(count, int), np.arange(1, count+1), np.arange(1, count+1)%count+1))
    rim = cap[1:]-cap[0]
    normals = unit(np.cross(rim, np.roll(rim, -1, axis=0)))
    top = unit(accumulated(normals, cap_faces, len(cap)))
    uv = np.column_stack((cap[:, 0], -cap[:, 2]))/max(1.2, width)
    m.add("basalt", cap, top, uv, cap_faces)


def sea_fan(m, rng, root, height, yaw):
    """向流性的多级侧枝共用一片扇面，颜色在末级过渡。"""
    horizontal = X*np.cos(yaw)+Z*np.sin(yaw)

    def branch(origin, tilt, scale, order):
        lateral = np.sin(tilt)*horizontal+rng.uniform(-.17, .17)*Z
        tip = origin+scale*(Y*np.cos(tilt)+lateral+.14*X)
        radius = scale*(.046+.011*order)
        m.cylinder("coral" if order else "straw", origin, tip, radius, 4, tip=radius*.60, caps=False)
        if order:
            for side in (-1, 1):
                angle = tilt*.75+side*rng.uniform(.31, .87)
                branch(tip-.029*scale*Y, angle, scale*rng.uniform(.59, .83), order-1)

    for tilt in (-1.36, -.84, -.29, .26, .79, 1.27):
        branch(root-.08*height*Y, tilt, height*rng.uniform(.25, .4), 4)


# 各色带沿生长方向依次记录基部、主体与末梢。留出边距供 mip 平滑。
TINTS = [
    ([37, 46, 21], [79, 99, 40], [145, 148, 54]),       # 褐藻
    ([22, 45, 25], [57, 112, 59], [138, 168, 77]),     # 海草
    ([91, 35, 33], [207, 61, 36], [248, 146, 69]),     # 桔红盘珊瑚
    ([72, 33, 70], [187, 80, 91], [255, 192, 157]),    # 紫红盘珊瑚
    ([89, 54, 35], [201, 124, 40], [251, 182, 63]),    # 管海绵
    ([97, 24, 31], [234, 89, 59], [255, 198, 137]),    # 海葵
    ([41, 46, 94], [154, 115, 170], [238, 213, 238]),
    ([37, 64, 61], [94, 151, 118], [193, 218, 166]),
]


def life_map():
    y, x = np.mgrid[:128, :256]
    u = x/256.
    v = y/127.
    rng = np.random.default_rng(SEED+10)
    fibers = 7.*np.cos(2*np.pi*(u*32.+v*.2))+4.*rng.normal(size=x.shape)
    gradient = smooth(.08, .66, v)[..., None]
    rim = smooth(.77, .87, v)[..., None]
    strips = []
    for base, body, tip in TINTS:
        color = ((1.-gradient)*base+gradient*body)*(1.-rim)+rim*tip
        strips.append(color+fibers[..., None])
    return np.vstack(strips)


def life_patch(m, p, tint):
    rows, columns, _ = p.shape
    f = grid(rows, columns)
    u, v = np.meshgrid(np.linspace(.04, .96, columns), np.linspace(.10, .9, rows))
    uv = np.stack((u, (v+tint)/len(TINTS)), axis=-1)
    pos = p.reshape(-1, 3)
    a, b, c = pos[f].transpose(1, 0, 2)
    n = unit(accumulated(unit(np.cross(b-a, c-a)), f, len(pos)))
    m.add("reef-life", p, n, uv, f)


def anemone(m, rng, origin, height, tint):
    root = origin-.12*height*Y
    m.cylinder("coral", root, root+.34*height*Y, .37*height, 10, tip=.46*height)
    angles4 = angles(4, True)[:, None]
    t = np.array([0., .35, .69, .9, 1.])[:, None]
    for theta in angles(19):
        radial = np.cos(theta)*X+np.sin(theta)*Z
        r = rng.uniform(.13, .40)
        rise = rng.uniform(.53, .89)
        bend = rng.uniform(.19, .64)
        guide = root+height*((.26+rise*t)*Y+(r+bend*t*t)*radial+.16*t*X)
        axis = unit(np.gradient(guide, axis=0))
        tangent = unit(np.cross(axis, radial))
        ring = np.cos(angles4)*tangent[:, None]+np.sin(angles4)*np.cross(axis, tangent)[:, None]
        radii = np.array([.079, .063, .043, .051, .021])[:, None, None]
        life_patch(m, guide[:, None]+ring*height*radii, tint)


def sponges(m, rng, root, height):
    for t in angles(6):
        outward = np.sin(t)*X+np.cos(t)*Z
        a = root+height*(.20*outward-.11*Y)
        b = a+height*(rng.uniform(.51, 1.)*Y+.26*outward)
        r = height*rng.uniform(.064, .114)
        axis = unit(b-a)
        u, v = axes(axis)
        alpha = angles(8, True)
        circle = np.outer(np.cos(alpha), u)+np.outer(np.sin(alpha), v)
        life_patch(m, np.array([a+.56*r*circle, b+r*(circle-.43*axis), b+r*.91*circle,
                                b+.67*r*circle, b+r*(.64*circle-.5*axis)]), 4)
        m.cylinder("oxide", b-r*axis, b-.48*r*axis, .64*r, 8, caps=True)


def grass(m, rng, root, height, kind):
    """狭长叶向主流方向弯曲，叶中脊与扭转方向独立。"""
    t = np.linspace(0., 1., 7)[:, None]
    for theta in angles(16):
        axis = np.cos(theta)*X+np.sin(theta)*Z
        width = rng.uniform(.06, .11) if kind == 0 else rng.uniform(.018, .048)
        flex = rng.uniform(.13, .59)
        phase = rng.uniform(0., 2*np.pi)
        spread = .05+.20*t+flex*t*t+.064*np.cos(t*6.+phase)
        guide = root+height*((t*rng.uniform(.68, 1.16)-.13)*Y+axis*spread+.26*t*t*X)
        yaw = theta+1.5+.58*np.sin(3.*t+phase)
        offset = width*height*(np.cos(yaw)*X+np.sin(yaw)*Z)*(.08+np.sin(t*2.93+.23)**2)
        rib = guide+.15*np.cross(Y, offset)
        life_patch(m, np.stack((guide-offset, rib, guide+offset), axis=1), kind)


def shelves(m, rng, root, size, tint):
    """层叠盘珊瑚。边缘有独立的皱褶和浅色生长环。"""
    t = angles(22, True)[:, None]
    fraction = np.array([.045, .51, .86, 1.])[:, None, None]
    m.cylinder("coral", root-.13*size*Y, root+.84*size*Y, .17*size, 8, tip=.069*size)
    for i in range(5):
        a = i*2.4
        phase = rng.uniform(0., 6.28)
        offset = np.cos(a)*X+np.sin(a)*Z
        radius = (1.-.12*i)*size
        wave = 1.+.11*np.sin(5*t+phase)+.072*np.cos(8*t-phase)+.13*np.sin(3*t+phase)
        edge = .34*offset+wave*(np.cos(t)*X+np.sin(t)*Z)
        skirt = .31+.066*np.cos(9*t+phase)+.17*np.cos(3*t+phase)
        p = root+size*(.06+.18*i)*Y+radius*(fraction*edge+fraction**2*skirt*Y)
        life_patch(m, p, tint)


def reef_height(m):
    """先投影静态岩石，按最高表面确定生物的附着点。"""
    tri = np.concatenate([p[f] for label, p, _, _, f in m.batches() if label in ("silt", "basalt")])
    p, q, r = tri.transpose(1, 0, 2)
    u, v = q-p, r-p
    det = u[:, 0]*v[:, 2]-u[:, 2]*v[:, 0]
    scale = np.divide(1., det, out=np.zeros_like(det), where=abs(det) > 1.e-10)

    def surface(x, z):
        dx, dz = x-p[:, 0], z-p[:, 2]
        a = (dx*v[:, 2]-dz*v[:, 0])*scale
        b = (dz*u[:, 0]-dx*u[:, 2])*scale
        valid = (det < -1.e-10) & (a >= 0.) & (b >= 0.) & (a+b <= 1.)
        y = p[:, 1]+a*u[:, 1]+b*v[:, 1]
        return np.array([x, y[valid].max(), z])

    return surface


def colonize(m):
    at = reef_height(m)
    rng = np.random.default_rng(SEED+9)
    for x, z, h in [(-2.5, 2.65, .80), (3.94, 1.83, .72), (-5.68, 1.22, .89),
                    (.32, -4.57, .59), (4.18, -2.49, .64)]:
        sea_fan(m, rng, at(x, z), h, rng.uniform(-.74, .51))
    for x, z, h in [(-3.88, 1.21, .29), (-1.97, 2.69, .22), (3.30, 2.87, .24),
                    (5.71, 1.21, .41), (-1.42, -4.34, .44), (3.21, -3.46, .31),
                    (-.19, 2.83, .16), (-.46, 2.42, .19), (2.99, 1.81, .21)]:
        sponges(m, rng, at(x, z), h)
    for x, z, h, tint in [(-2.12, 2.14, .36, 2), (-1.79, 2.34, .23, 3), (.10, 3.77, .21, 3),
                          (3.41, 2.68, .31, 2), (3.16, 2.44, .22, 2), (4.12, 1.15, .35, 3),
                          (-4.05, .91, .29, 3), (-1.02, -4.63, .32, 2), (.1, -4.04, .39, 3)]:
        shelves(m, rng, at(x, z), h, tint)
    for x, z, h, tint in [(-1.55, 2.77, .19, 6), (-.57, 3.62, .16, 5), (.02, 3.36, .13, 7),
                          (3.02, 2.36, .19, 6), (3.29, 2.22, .21, 6), (-.83, .67, .18, 7),
                          (-2.63, 1.91, .17, 5), (4.27, 2.41, .18, 7)]:
        anemone(m, rng, at(x, z), h, tint)
    for i, (x, z, height) in enumerate([(-2.7, 1.48, .5), (-1.78, 2.05, .28), (-3.95, .35, .48),
                                      (3.68, 1.65, .59), (3.13, 1.84, .31), (-.66, 2.97, .37),
                                      (-.19, 3.56, .24), (.83, 3.91, .22), (-4.08, -1.23, .53),
                                      (1.78, -2.88, .42), (-1.65, -3.61, .42), (1.87, 1.35, .19)]):
        for _ in range(3):
            base = at(rng.normal(x, .17), rng.normal(z, .19))
            grass(m, rng, base, height*rng.uniform(.63, 1.18), i % 2)


def reef(m):
    rng = np.random.default_rng(SEED)
    seafloor(m)
    # 前景、侧翼、后方渐隐的柱状玄武岩。避开出光锥及右侧标板射线。
    ledges = [(-3.87, 1.2, 1.1, .65), (-2.58, 2.67, 1.5, .81), (.12, 3.78, .85, .46),
              (3.3, 2.91, 1.02, .51), (4.39, 1.89, 1.28, 1.02), (5.7, 1.2, 1.46, .91),
              (-5.6, -.75, 1.4, 2.3), (-6.8, -2., 1.8, 3.2), (-6.8, 2.7, 1.41, .81),
              (-1.45, -4.3, 1.55, .58), (1., -4.8, 1.52, .94), (3.32, -3.51, 1.18, .75),
              (5.45, -2.1, 1.92, 1.32), (7.54, -4., 1.26, 2.4), (6.8, -8.9, 1.6, 4.35),
              (-8., -5., 2.56, 2.62), (-6.5, -7.72, 1.69, 2.65), (-3., -10., 2.12, 2.03),
              (.37, -9.67, 1.35, 1.32), (3.5, -8.19, 1.76, 1.49), (-8.85, 1.74, 1.9, 2.9),
              (-8.64, -8.82, 2.26, 5.58), (5.87, -6.3, 1.77, 2.59)]
    for x, z, width, h in ledges:
        y = bed(x, z)
        angle = rng.uniform(-.45, .45)
        stone(m, rng, [x, y, z], (width, h, width*.76), angle)
        for _ in range(3):
            x1, z1 = rng.normal(x, width*.67), rng.normal(z, width*.48)
            if abs(x1) < 3.39 and -2.7 < z1 < 1.65:
                continue
            radius = rng.uniform(.32, .89)*width
            stone(m, rng, [x1, bed(x1, z1), z1], (radius, h*rng.uniform(.26, .87), radius*.66), angle)
    for _ in range(228):
        x, z = rng.uniform(-5., 4.7), rng.uniform(-3., 3.8)
        if abs(x) < .61 and abs(z) < .61:
            continue
        radius = .024+.27*rng.random()**3
        base = np.array([x, bed(x, z)-.04*radius, z])
        stone(m, rng, base, (radius, radius*rng.uniform(.32, .81), .64*radius), rng.uniform(-1.3, 1.3))
    # 侧湾与主观测区之间的岩脊遮住远端标板。
    for x, z, h, span in ((8., -2.47, 5.05, 2.26), (8.45, .23, 4.12, 2.25),
                          (8.52, -5.12, 4.88, 2.56), (7.81, 2.68, 2.76, 1.89)):
        stone(m, rng, [x, bed(x, z), z], (span, h, 1.52), 1.43)
    colonize(m)


def station():
    model = Model()
    mooring(model)
    floodlight(model)
    instruments(model)
    calibration(model)
    reef(model)
    return model


def value_noise(rng, size, cells):
    """整数周期的双三次平滑值噪声。"""
    x = np.arange(size)*cells/size
    i = x.astype(int)
    t = smooth(0., 1., x-i)
    grid_values = rng.normal(size=(cells, cells))
    rows = grid_values[:, i]*(1.-t)+grid_values[:, (i+1) % cells]*t
    return rows[i]*(1.-t[:, None])+rows[(i+1) % cells]*t[:, None]


def finish(mat):
    """底色为 sRGB。正 Y 法线及金属粗糙度按线性值编码。"""
    order = ("silt", "basalt", "yellow", "alloy", "mooring")
    size = (512, 512, 256, 128, 128)[order.index(mat)]
    rng = np.random.default_rng(SEED+order.index(mat)+1)
    a, b, c, d, grit = [value_noise(rng, size, k) for k in (5, 14, 39, 86, size)]
    y, x = np.mgrid[:size, :size]/size
    if mat == "silt":
        waves = np.cos(2*np.pi*(y*11+x*2)+1.72*a+.54*b+.16*c)
        # 局部平沙打断条纹。入射光掠过时，浅小起伏即可留下水纹。
        trough = np.maximum(0., waves)**1.45*smooth(-.84, .71, b+.51*a+.14*c)
        shell = smooth(2., 2.5, grit)*54.-smooth(1.9, 2.7, d)*36.
        tone = 12*a+7*b+5*c+6*d+11*grit-11*trough+shell
        rgb = [165, 156, 139]+tone[..., None]
        height = -.16*trough+.013*grit+.0008*shell+.032*b
        roughness = .79+.039*b+.04*d
        metal = np.zeros_like(roughness)
    elif mat == "basalt":
        quartz = 1.-smooth(.01, .11, abs(np.sin(np.pi*(x*5-y*9)+a+.39*b+.13*c)))
        fissure = 1.-smooth(.01, .12, abs(c+.24*d+.31*a))
        mineral = smooth(.38, 1.54, a+.33*b+.18*grit)
        layer = np.sin(np.pi*(2.*x+14.*y)+.93*a+.36*b+.17*c)
        crack = 1.-smooth(.03, .21, abs(layer-.4))
        matting = smooth(.88, 1.32, b+.37*a+.2*d+.31*grit)
        tone = 13*a+10*b+9*c+9*d+6*grit+21*quartz-18*fissure+6*layer-13*crack
        rgb = [82, 88, 88]+mineral[..., None]*[36., 17., -3.]+tone[..., None]
        rgb += matting[..., None]*[7., 14., -17.]
        height = .25*b+.15*c+.064*d+.024*grit-.077*fissure+.046*quartz-.089*crack
        roughness = .74+.092*b+.065*d
        metal = np.zeros_like(roughness)
    else:
        # 沉积物落在点蚀的凹陷处。旧漆边缘露出金属和细窄氧化带。
        limit = 1.39 if mat == "yellow" else 1.03
        pit = smooth(limit, limit+.64, b+.54*d+.37*grit+.26*a)
        seam = smooth(.88, 1.23, c+.42*d)*smooth(.42, 1.5, a)
        wear = np.maximum(pit, seam)
        if mat == "yellow":
            scratch = abs(np.sin(np.pi*(x*31.+y*5.)+.25*b+.17*d))
            wear = np.maximum(wear, (1.-smooth(.05, .19, scratch))*smooth(.65, 1.7, b+.42*grit))
            rgb = [241, 173, 33]+(5*a+4*c+4*grit)[..., None]
            rgb = rgb*(1.-wear[..., None])+[138., 75., 41.]*wear[..., None]
            roughness = .38+.052*d+.26*wear
            metal = .08+.51*pit
        else:
            base = [95, 87, 80] if mat == "mooring" else [172, 181, 183]
            rgb = base+(9*a+10*b+6*c+4*grit)[..., None]
            rgb += wear[..., None]*[18., -24., -37.]
            roughness = (.51 if mat == "mooring" else .31)+.27*wear+.074*c
            metal = .83-.51*wear
        height = .015*b+.009*c+.006*grit-.055*pit
    du = np.roll(height, 1, 1)-np.roll(height, -1, 1)
    dv = np.roll(height, 1, 0)-np.roll(height, -1, 0)
    normal = unit(np.stack((du, dv, np.ones_like(du)), axis=-1))
    mr = np.stack((np.ones_like(roughness), np.clip(roughness, .14, 1.), metal), axis=-1)
    return rgb, (normal+1.)*127.5, mr*255.


# 常量底色为线性值。贴图材质以文件中的逐像素值为准。
MATERIALS = {
    "silt": None, "basalt": None, "yellow": None, "alloy": None, "mooring": None,
    "ballast": ((.19, .185, .155), .81, 0.),
    "reef-life": ((1., 1., 1.), .75, 0.),
    "graphite": ((.016, .023, .032), .44, .23),
    "ceramic": ((.73, .78, .76), .32, .09),
    "oxide": ((.74, .062, .013), .58, .07),
    "straw": ((.78, .397, .108), .79, 0.),
    "coral": ((.81, .128, .051), .83, 0.),
    "calibration": ((.84, .01, .005), .89, 0.),
    "lens": ((.78, .57, .29), .18, 0.),
}


def uri(mime, data):
    return "data:"+mime+";base64,"+base64.b64encode(data).decode("ascii")


def encode(model, name):
    data = bytearray()
    views, accessors, parts, materials, images = [], [], [], [], []

    def buffer(a, kind):
        scalar = kind == "SCALAR"
        a = np.asarray(a, dtype="<u2" if scalar and a.max() < 65535 else "<u4" if scalar else "<f4")
        data.extend(bytes(-len(data) % 4))
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=a.nbytes, target=34963 if scalar else 34962))
        data.extend(a.tobytes())
        item = dict(bufferView=len(views)-1, componentType=(5123 if a.itemsize == 2 else 5125) if scalar else 5126,
                    type=kind, count=len(a))
        if kind == "VEC3":
            item.update(min=a.min(axis=0).tolist(), max=a.max(axis=0).tolist())
        accessors.append(item)
        return len(accessors)-1

    def texture(values):
        stream = io.BytesIO()
        Image.fromarray(np.rint(np.clip(values, 0, 255)).astype(np.uint8)).save(stream, format="PNG")
        images.append(dict(uri=uri("image/png", stream.getvalue())))
        return dict(index=len(images)-1)

    for mat, p, n, uv, faces in model.batches():
        attrs = dict(POSITION=buffer(p, "VEC3"), NORMAL=buffer(n, "VEC3"))
        pbr = {}
        material = dict(name=mat, pbrMetallicRoughness=pbr)
        if MATERIALS[mat] is None:
            attrs.update(TEXCOORD_0=buffer(uv, "VEC2"), TANGENT=buffer(tangents(p, n, uv, faces), "VEC4"))
            base_color, normal, params = finish(mat)
            pbr.update(baseColorTexture=texture(base_color), metallicRoughnessTexture=texture(params))
            material["normalTexture"] = texture(normal)
        else:
            color, rough, metal = MATERIALS[mat]
            pbr.update(baseColorFactor=[*color, 1.], roughnessFactor=rough, metallicFactor=metal)
        if mat == "reef-life":
            attrs.update(TEXCOORD_0=buffer(uv, "VEC2"))
            material.update(doubleSided=True)
            pbr.update(baseColorTexture=texture(life_map()))
        if mat == "lens":
            material.update(emissiveFactor=[1., 0.112, 0.019],
                            extensions={"KHR_materials_emissive_strength": {"emissiveStrength": 26.0}})
        parts.append(dict(attributes=attrs, material=len(materials), indices=buffer(faces.ravel(), "SCALAR")))
        materials.append(material)
    doc = dict(asset=dict(version="2.0", generator=VERSION, extras=dict(seed=SEED)),
               scene=0, scenes=[dict(nodes=[0])], nodes=[dict(name=name, mesh=0)],
               meshes=[dict(primitives=parts)], materials=materials,
               textures=[dict(source=i) for i in range(len(images))], images=images,
               accessors=accessors, bufferViews=views,
               buffers=[dict(byteLength=len(data), uri=uri("application/octet-stream", data))])
    if "lens" in model.parts:
        doc["extensionsUsed"] = ["KHR_materials_emissive_strength"]
    return (json.dumps(doc, allow_nan=False, separators=(",", ":"))+"\n").encode("utf-8")


def build(output):
    output.mkdir(parents=True, exist_ok=True)
    for name, generate in (("station", station), ("chain-link", chain)):
        path = output/(name+".gltf")
        payload = encode(generate(), name)
        if path.exists():
            if path.read_bytes() != payload:
                raise FileExistsError(f"请指定新的导出目录，保留已有文件 {path}")
        else:
            with path.open("xb") as handle:
                handle.write(payload)
        print(name, len(payload), hashlib.sha256(payload).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="两个模型的输出目录")
    build(parser.parse_args().output)

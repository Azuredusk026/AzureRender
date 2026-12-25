"""海洋示例的米制曲面、管线和切线坐标系。Y 轴向上。"""
from functools import lru_cache

import numpy as np


SEED = 170023
X, Y, Z = np.eye(3)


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
    t = unit(u-n*np.sum(u*n, axis=1, keepdims=True))
    # 三角形的 UV 方向决定副切线符号。折缝两侧共用法线，各自保留切线。
    w = np.empty(len(p))
    w[faces] = np.sign(determinant)[:, None]
    if np.any(w[faces] != np.sign(determinant)[:, None]):
        raise ValueError("镜像纹理边缘必须拆分顶点")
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


def value_noise(rng, size, cells):
    """整数周期的双三次平滑值噪声。"""
    x = np.arange(size)*cells/size
    i = x.astype(int)
    t = smooth(0., 1., x-i)
    grid_values = rng.normal(size=(cells, cells))
    rows = grid_values[:, i]*(1.-t)+grid_values[:, (i+1) % cells]*t
    return rows[i]*(1.-t[:, None])+rows[(i+1) % cells]*t[:, None]


def surface(m, material, p, uv, faces, weld=None):
    """按夹角分离折返处的法线。纹理缝两侧仍共用平滑法线。"""
    p = p.reshape(-1, 3)
    uv = uv.reshape(-1, 2)
    a, b, c = p[faces].transpose(1, 0, 2)
    normal = unit(np.cross(b-a, c-a))
    if weld is None:
        n = unit(accumulated(normal, faces, len(p)))
    else:
        n = unit(accumulated(normal, weld[faces], weld.max()+1))[weld]
    # 翻边与空腔会沿同一纹理带折返，在保留平滑法线后拆开两种手性。
    s, t, r = uv[faces].transpose(1, 0, 2)
    du, dv = t-s, r-s
    mirror = du[:, 0]*dv[:, 1] < du[:, 1]*dv[:, 0]
    if mirror.any() and not mirror.all():
        keys, indices = np.unique(faces+mirror[:, None]*len(p), return_inverse=True)
        source = keys % len(p)
        p, n, uv = p[source], n[source], uv[source]
        faces = indices.reshape(-1, 3)
    hard = (np.sum(n[faces]*normal[:, None], axis=2) < .09).any(axis=1)
    if hard.any():
        m.add(material, p[faces[hard]], np.repeat(normal[hard], 3, axis=0),
              uv[faces[hard]], np.arange(hard.sum()*3))
        used, indices = np.unique(faces[~hard], return_inverse=True)
        if len(used):
            m.add(material, p[used], n[used], uv[used], indices)
    else:
        m.add(material, p, n, uv, faces)


def patch(m, material, p, uv, *, closed=False, reverse=False):
    rows, columns = p.shape[:2]
    faces = grid(rows, columns)
    seam = None
    if closed:
        seam = np.arange(rows*columns)
        seam[columns-1::columns] = seam[::columns]
    surface(m, material, p, uv, faces[:, ::-1] if reverse else faces, seam)


@lru_cache(maxsize=12)
def cube_charts(cells):
    """六张等角投影图，棱边的重复点在形变之前合并。"""
    k = np.arange(-cells, cells+1, 2)
    u, v = np.meshgrid(k, k)
    coords, faces, uv = [], [], []
    for n in np.vstack([np.eye(3), -np.eye(3)]):
        right, up = axes(n)
        pos = cells*n + u[..., None]*right + v[..., None]*up
        faces.append(grid(cells+1, cells+1)+len(coords)*(cells+1)**2)
        coords.append(pos.reshape(-1, 3))
        uv.append(np.column_stack((u.ravel(), v.ravel()))/cells)
    xyz, seam = np.unique(np.concatenate(coords), axis=0, return_inverse=True)
    # 五个露在沙面以上的面共用一个等距方位投影。把接缝收在向下的底面。
    direction = unit(np.tan(xyz*(np.pi/(4*cells))))
    seam = seam.ravel()
    underside = np.arange(len(seam))//((cells+1)**2) == 4
    keyed = seam + underside*len(xyz)
    _, unique, weld = np.unique(keyed, return_index=True, return_inverse=True)
    source = seam[unique]
    cap = underside[unique]
    points = direction[source]
    r = np.hypot(points[:, 0], points[:, 2])
    scale = np.arctan2(r, points[:, 1])/np.maximum(r, 1.e-12)
    polar = points[:, [0, 2]]*scale[:, None]
    polar[cap] = np.concatenate(uv)[unique[cap]]
    return direction, source, polar, weld.ravel()[np.concatenate(faces)]

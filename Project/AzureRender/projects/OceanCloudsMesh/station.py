"""生成 07 号海底观测站、海草和单节锚链。长度单位为米，Y 轴向上。"""
import argparse
import hashlib
from pathlib import Path

import numpy as np

from marine_gltf import Gltf
from marine_geometry import (Model, SEED, X, Y, Z, angles, axes, grid, patch, smooth,
                             unit, value_noise)
from reef_bed import (CAMERA_BASE, basalt_maps, bed, benthic_maps, boulders, rubble, sand_maps,
                      seafloor, stone, trim_buried_stone)
from reef_life import colonize, life_maps, meadow


VERSION = "OceanCloudsMesh station 3"
CHAIN_VERSION = "OceanCloudsMesh mooring 2"
LAMP = np.array([-2.4, -7.8, -1.6])
PILLARS = ((*CAMERA_BASE, .14), (2.6, .9, .12))
EYE = np.array([0., -10.25, 0.])
CALIBRATION = np.array([12., -10., 5.])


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
    radius = .57*diameter
    m.cylinder("ballast", center-.56*Y, center-.009*Y, radius+.042, 24, tip=radius, bevel=.026)
    m.ring("alloy", center-.085*Y, Y, radius+.008, .013, 24)
    for angle in angles(8):
        radial = np.cos(angle)*X+np.sin(angle)*Z
        brace = center+.51*diameter*radial
        m.cylinder("graphite", brace-.018*Y, brace+.006*Y, .024*diameter, 12)
        m.cylinder("alloy", brace+.006*Y, brace+.021*Y, .017*diameter, 6)
    m.cylinder("graphite", center-.02*Y, center+.04*Y, .5*diameter, 32)
    m.cylinder("alloy", center+.04*Y, center+.11*Y, .485*diameter, 32, bevel=.012)
    m.ring("graphite", center+.094*Y, Y, .484*diameter, .008, 32)
    clamp_ring(m, center+.11*Y, Y, .405*diameter, .027, 8)


def mooring(m):
    foot(m, 0, 0, .96)
    m.cylinder("yellow", EYE-.56*Y, EYE-.30*Y, .32, 20, tip=.225, bevel=.014)
    m.cylinder("graphite", EYE-.35*Y, EYE-.29*Y, .268, 20, bevel=.01)
    m.cylinder("alloy", EYE-.30*Y, EYE-.12*Y, .16, 20, tip=.075, bevel=.018)
    m.cylinder("graphite", EYE-.16*Y, EYE-.097*Y, .083, 16)
    m.ring("alloy", EYE, Z, .11, .025, 28)
    for a in angles(8):
        side = np.cos(a)*X+np.sin(a)*Z
        m.cylinder("alloy", EYE-.55*Y+.318*side, EYE-.338*Y+.226*side, .022, 10)
    for angle in angles(8):
        radial = np.cos(angle)*X+np.sin(angle)*Z
        tag = EYE-.78*Y+.551*radial
        m.box("oxide", tag, (.13, .046, .018), (np.cross(Y, radial), Y, radial), .005)


def floodlight(m):
    """广角防护罩的最后一片玻璃退入出光点后方，给内置摆镜留出扫角。"""
    d = unit(np.array([1., -.32, .42]))
    u, v = axes(d)
    pivot = LAMP-.44*d
    base = np.array([pivot[0], -10.82, pivot[2]])
    foot(m, base[0], base[2], .8)
    m.cylinder("graphite", base, pivot-.43*Y, .17, 28, tip=.109)
    for h in (1.96, 2.38):
        m.cylinder("yellow", base+h*Y, base+(h+.056)*Y, .151, 28, bevel=.01)
    for a in angles(3):
        side = np.cos(a)*X+np.sin(a)*Z
        point = base+.42*side
        point[1] = bed(point[0], point[2])-.11
        m.cylinder("alloy", point, base+1.98*Y+.118*side, .033, 14)
        m.cylinder("graphite", point, point+.22*Y, .072, 16, bevel=.012)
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
    m.ring("alloy", LAMP-.19*d, d, .303, .009, 40)
    for a in angles(32):
        radial = u*np.cos(a)+v*np.sin(a)
        m.cylinder("graphite", LAMP-.126*d+.33*radial, LAMP-.093*d+.33*radial, .009, 8)
    for angle in angles(8):
        radial = u*np.cos(angle)+v*np.sin(angle)
        eye = LAMP + .181*radial
        m.cylinder("alloy", eye-.065*d, eye-.045*d, .068, 14)
        m.cylinder("lens", eye-.046*d, eye-.040*d, .056, 14)
        m.ring("graphite", eye-.044*d, d, .06, .005, 20)
        bolt = LAMP + .287*radial
        m.cylinder("graphite", bolt-.069*d, bolt-.046*d, .012, 6)
    m.cable("graphite", .031, LAMP-.79*d, pivot-1.48*d-.13*Y, pivot-.8*d-1.7*Y,
            pivot-1.22*Y)
    for h in (.18, 1.78, 2.23):
        m.cylinder("alloy", base+h*Y, base+(h+.053)*Y, .174-.018*h, 16)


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


def clamp_ring(m, p, axis, radius, rod, bolts):
    """在法兰密封圈之外沿圆周错开放置垫片和螺柱。"""
    u, v = axes(axis)
    for a in angles(bolts):
        b = p+radius*(u*np.cos(a)+v*np.sin(a))
        m.cylinder("alloy", b-.24*rod*axis, b+.19*rod*axis, 1.36*rod, 10)
        m.cylinder("graphite", b+.19*rod*axis, b+.88*rod*axis, rod, 6)


def transducer(m, root, axis, radius):
    """嵌套耐压窗、密封垫、遮光环与凸透镜。"""
    for mat, offset, end, r in (
            ("graphite", -.66, .13, 1.02), ("alloy", .06, .28, 1.13),
            ("yellow", .28, .41, 1.01), ("graphite", .40, .48, .87),
            ("alloy", .48, .52, .75), ("graphite", .52, .55, .67)):
        m.cylinder(mat, root+offset*radius*axis, root+end*radius*axis, r*radius, 32, bevel=.027*radius)
    m.ring("graphite", root+.275*radius*axis, axis, 1.085*radius, radius*.023, 32)
    clamp_ring(m, root+.279*radius*axis, axis, 1.056*radius, .04*radius, 8)
    u, v = axes(axis)
    a = angles(40, True)[:, None]
    t = np.linspace(.064, .48*np.pi, 10)[:, None, None]
    normal = np.cos(t)*axis+np.sin(t)*(np.cos(a)*u+np.sin(a)*v)
    p = root+radius*((.53+.33*np.cos(t))*axis+.645*(normal-np.cos(t)*axis))
    # 法线取椭球梯度，镜片下方由深色底座封口。
    n = unit(normal+(.645/.33-1.)*np.cos(t)*axis)
    # 玻璃坐标在视窗中心连续，边缘留出最小滤波带。
    tex = .5+.486*normal @ np.stack([u, v]).T
    m.add("port", p, n, tex, grid(len(t), len(a))[:, ::-1])
    i = np.arange(len(a)-1)
    cap = np.vstack([root+.86*radius*axis, p[0, :-1]])
    m.add("port", cap, np.vstack([axis, n[0, :-1]]), np.vstack([[.5, .5], tex[0, :-1]]),
          np.column_stack([i*0, i+1, (i+1) % len(i)+1]))


def instruments(m):
    """圆柱形水下相机和独立刻度杆，保留两条标准灯锥遮挡射线。"""
    p = np.array([PILLARS[0][0], -9.91, PILLARS[0][1]])
    front = unit(.28*X+Z)
    right = np.cross(Y, front)
    foot(m, p[0], p[2], .65)
    m.cylinder("yellow", p-.94*Y, p+1.41*Y, .14, 40)
    # 双层端盖、绝缘衬套和点蚀的粉末喷涂外壳。
    for mat, low, high, r in (
            ("graphite", -.85, -.61, .179), ("alloy", -.72, -.62, .232),
            ("yellow", -.64, -.51, .324), ("graphite", -.54, -.47, .326),
            ("ceramic", -.48, .36, .304), ("alloy", .33, .43, .333),
            ("graphite", .42, .48, .313), ("yellow", .47, .59, .297),
            ("alloy", .58, .67, .219), ("graphite", .64, .72, .174),
            ("ceramic", 1.24, 1.32, .144), ("oxide", 1.32, 1.38, .144),
            ("graphite", 1.38, 1.46, .178), ("alloy", 1.45, 1.52, .166)):
        m.cylinder(mat, p+low*Y, p+high*Y, r, 40, bevel=.013)
    for y in (-.36, .26):
        m.cylinder("yellow", p+y*Y, p+(y+.042)*Y, .312, 40, bevel=.006)
        m.ring("graphite", p+(y-.014)*Y, Y, .305, .009, 40)
    for y, r in ((-.61,.392),(.49,.392)):
        m.ring("yellow", p+y*Y, Y, r, .023, 40)
    for a in angles(6)+np.pi/6:
        radial = right*np.sin(a)+front*np.cos(a)
        for y in (-.61, .49):
            c = p+y*Y
            m.cylinder("alloy", c+.26*radial, c+.401*radial, .026, 10, bevel=.006)
        c = p+.392*radial
        m.cylinder("alloy", c-.61*Y, c+.49*Y, .016, 10)
        for y in (-.56,.44):
            m.cylinder("graphite", c+(y-.022)*Y, c+(y+.022)*Y, .023, 10)
    transducer(m, p+.061*Y+.32*front, front, .154)
    nameplate(m, p-.204*Y+.325*front, .436, right)
    for side in (-1, 1):
        c = p+side*.259*right+.51*Y
        m.cylinder("alloy", c, c+.119*Y, .044, 16, bevel=.009)
        m.cylinder("graphite", c+.11*Y, c+.167*Y, .036, 14, bevel=.005)
        m.cable("graphite", .016, c+.155*Y, c+.51*Y, p-.28*front+.74*Y, p-.108*front+.54*Y)
    # 相机上方的换能器颈部有护套、卡箍与六条进水槽。
    for h in (.78, 1.122):
        m.cylinder("graphite", p+h*Y, p+(h+.033)*Y, .148, 32, bevel=.005)
        m.ring("alloy", p+(h+.017)*Y, Y, .149, .006, 32)
    for a in angles(6)+.25:
        radial = right*np.sin(a)+front*np.cos(a)
        c = p+.142*radial
        m.cylinder("graphite", c+.924*Y, c+1.051*Y, .009, 8, bevel=.004)
    for a in angles(3):
        radial = X*np.sin(a)+Z*np.cos(a)
        c = p+1.49*Y+.081*radial
        axis = unit(Y+.46*radial)
        m.cylinder("graphite", c, c+.116*axis, .065, 18, bevel=.009)
        m.cylinder("alloy", c+.11*axis, c+.14*axis, .06, 18, bevel=.004)
        m.cylinder("glass", c+.138*axis, c+.144*axis, .048, 18)
    # 独立标杆只有两米高。游动通道从相机和标杆中间穿过。
    x, z, r = PILLARS[1]
    base = np.array([x, -10.81, z])
    foot(m, x, z, .59)
    m.cylinder("yellow", base, base+1.69*Y, r, 32)
    for lo, hi, mat, rad in (
            (.0,.09,"graphite",.176), (.09,.18,"yellow",.156), (.18,.21,"alloy",.151),
            (1.56,1.61,"oxide",.122), (1.66,1.73,"graphite",.15),
            (1.72,1.79,"yellow",.158), (1.788,1.82,"alloy",.143)):
        m.cylinder(mat, base+lo*Y, base+hi*Y, rad, 32, bevel=.006)
    for i in range(13):
        c = base+(.284+.10*i)*Y
        arc = np.linspace(-.67, .47 if i%5 == 0 else -.06, 7)[:, None]
        strip = c+.122*(X*np.sin(arc)+Z*np.cos(arc))
        p = np.stack((strip, strip+.016*Y))
        patch(m, "graphite", p, np.zeros((2, len(arc), 2)))
        if i:
            for j in range(1, 5):
                offset = .02*j
                line = strip[:3]+offset*Y
                patch(m, "graphite", np.stack((line, line+.005*Y)), np.zeros((2, 3, 2)))
    clamp_ring(m, base+1.821*Y, Y, .114, .014, 6)
    m.cylinder("graphite", base+1.82*Y, base+1.875*Y, .083, 24, bevel=.009)
    m.cylinder("glass", base+1.87*Y, base+1.902*Y, .069, 24, bevel=.011)


def calibration(m):
    """三块同深度的单色标板，标称距离落在朝向相机的表面。"""
    for dist, azimuth in ((2., -20.), (7., 0.), (15., 20.)):
        a = np.deg2rad(azimuth)
        p = CALIBRATION+dist*(X*np.sin(a)-Z*np.cos(a))
        m.box("calibration", p-.01*Z, (.40, .40, .02))
        m.box("alloy", p-.037*Z, (.432, .432, .034))
        m.cylinder("graphite", p-.08*Z, p-.08*Z-1.42*Y, .037, 10)
        m.box("ballast", p-.078*Z-1.24*Y, (.48, .33, .38), bevel=.013)


def station():
    model = Model()
    mooring(model)
    floodlight(model)
    instruments(model)
    calibration(model)
    seafloor(model)
    rng = np.random.default_rng(SEED+7)
    for block, cells in boulders():
        stone(model, rng, block, cells)
    rubble(model)
    trim_buried_stone(model)
    colonize(model)
    return model


def camera_window():
    """多层镜片的镀膜、压纹遮光环和光阑使用同一张径向投影。"""
    y, x = (np.indices((256, 256))+.5)/128.-1.
    radius = np.hypot(x, y)
    angle = np.arctan2(y, x)
    # 七片光阑围绕口径排列，内圈保留深色通光孔。
    sector = 2.*np.pi/7.
    radial = radius*np.cos((angle+.5*sector) % sector-.5*sector)
    pupil = smooth(.307, .325, radial)
    edge = smooth(.74, .84, radius)
    blade = ((angle/sector+radius*1.4) % 1.)*pupil
    sheen = np.exp(-42.*(radius-.54)**2)*(.59+.41*np.sin(angle+.44))
    lip = np.exp(-2400.*(radius-.758)**2)+.53*np.exp(-1600.*(radius-.913)**2)
    ridges = smooth(.55, .71, radius)*np.sin(142.*radius)
    color = [10., 17., 28.]+pupil[..., None]*[3., 13., 17.]+blade[..., None]*[12., 24., 26.]
    color += sheen[..., None]*[37., 65., 83.]+lip[..., None]*[91., 114., 118.]
    color += ridges[..., None]*[6., 7., 7.]+edge[..., None]*[13., 3., 8.]
    mr = np.stack([np.ones_like(edge), .095+.023*edge, .27+.31*edge], axis=2)
    return color, np.broadcast_to([127.5, 127.5, 255.], color.shape), mr*255.


def finish(mat):
    """底色为 sRGB。正 Y 法线及金属粗糙度按线性值编码。"""
    if mat == "port":
        return camera_window()
    if mat in ("silt", "basalt", "reef-life"):
        return {"silt": sand_maps, "basalt": basalt_maps, "reef-life": life_maps}[mat]()
    if mat == "ballast":
        rng = np.random.default_rng(SEED+26)
        coarse, grain, fine = [value_noise(rng, 256, k) for k in (5, 49, 256)]
        pore = smooth(1.2, 2.45, grain+.46*fine)
        algae = smooth(.55, 1.45, coarse-.3*grain)
        color = [134, 151, 178]+(13.*grain+9.*fine-38.*pore)[..., None]
        color += algae[..., None]*[-67., -22., -58.]
        height = .064*grain+.045*fine-.21*pore
        return benthic_maps(color, height, .87-.12*algae, 1.-.53*pore, 1.23)
    order = ("yellow", "alloy", "mooring")
    size = (384, 256, 128)[order.index(mat)]
    rng = np.random.default_rng(SEED+order.index(mat)+3)
    a, b, c, d, grit = [value_noise(rng, size, k) for k in (5, 14, 39, 86, size)]
    y, x = np.mgrid[:size, :size]/size
    # 沉积物落在点蚀的凹陷处。旧漆边缘露出金属和细窄氧化带。
    limit = 1.39 if mat == "yellow" else 1.03
    pit = smooth(limit, limit+.64, b+.54*d+.37*grit+.26*a)
    seam = smooth(.88, 1.23, c+.42*d)*smooth(.42, 1.5, a)
    wear = np.maximum(pit, seam)
    if mat == "yellow":
        scratch = abs(np.sin(np.pi*(x*31.+y*5.)+.25*b+.17*d))
        wear = np.maximum(wear, (1.-smooth(.05, .19, scratch))*smooth(.65, 1.7, b+.42*grit))
        rgb = [255, 162, 9]+(5*a+4*c+4*grit)[..., None]
        rgb = rgb*(1.-wear[..., None])+[138., 75., 41.]*wear[..., None]
        roughness = .38+.052*d+.26*wear
        metal = .08+.51*pit
    else:
        base = [151, 102, 69] if mat == "mooring" else [182, 202, 227]
        rgb = base+(9*a+10*b+6*c+4*grit)[..., None]
        rgb += wear[..., None]*[18., -24., -37.]
        roughness = (.39 if mat == "mooring" else .31)+.27*wear+.074*c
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
    "ballast": None, "port": None,
    "reef-life": None,
    "nacre": ((.86, .63, .41), .52, .08),
    "glass": ((.007, .051, .084), .11, .22),
    "graphite": ((.009, .029, .073), .44, .23),
    "ceramic": ((.91, .89, .79), .32, .09),
    "oxide": ((.99, .045, .012), .58, .07),
    "calibration": ((.84, .01, .005), .89, 0.),
    "lens": ((.78, .57, .29), .18, 0.),
}


def encode(model, name):
    mesh = Gltf(name, CHAIN_VERSION if name == "chain-link" else VERSION)
    for mat, p, n, uv, faces in model.batches():
        pbr = {}
        material = dict(name=mat, pbrMetallicRoughness=pbr)
        if MATERIALS[mat] is not None:
            color, rough, metal = MATERIALS[mat]
            pbr.update(baseColorFactor=[*color, 1.], roughnessFactor=rough, metallicFactor=metal)
        if mat == "reef-life":
            material.update(doubleSided=True)
        if mat in ("silt", "basalt", "reef-life", "ballast"):
            material["extras"] = {"azureRenderMaterial": {"schemaVersion": 1, "class": "generic",
                                                        "features": ["surface-ao"]}}
        if mat == "lens":
            material.update(emissiveFactor=[1., 0.112, 0.019],
                            extensions={"KHR_materials_emissive_strength": {"emissiveStrength": 26.0}})
        mesh.primitive(p, n, uv, faces, material, maps=finish(mat) if MATERIALS[mat] is None else None)
    if "lens" in model.parts:
        mesh.document["extensionsUsed"] = ["KHR_materials_emissive_strength"]
    return mesh.encode()


def build(output):
    output.mkdir(parents=True, exist_ok=True)
    site = station()
    for name, generate in (("station", lambda: encode(site, "station")),
                           ("chain-link", lambda: encode(chain(), "chain-link")),
                           ("meadow", lambda: meadow(site))):
        path = output/(name+".gltf")
        payload = generate()
        if path.exists():
            if path.read_bytes() != payload:
                raise FileExistsError(f"请指定新的导出目录，保留已有文件 {path}")
        else:
            with path.open("xb") as handle:
                handle.write(payload)
        print(name, len(payload), hashlib.sha256(payload).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="模型的输出目录")
    build(parser.parse_args().output)

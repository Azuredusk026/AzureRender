"""制作可编辑的小熊猫、短绒样件与展示台。坐标按引擎的 Y 轴向上。"""
import math
from math import cos, exp, pi, sin, sqrt, tanh
from pathlib import Path
import sys

import bpy
from mathutils import Vector as V

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE))
from export_mesh import export  # noqa: E402
from grove import twilight  # noqa: E402

HEAD = (0., 1.46, .095)
TAIL = (.10, .46, -.34)
EYE = (.314, .002, .648)
ORIGIN = (0., 0., 0.)
PUMPKIN = V((.74, .132, .027))
RUST = V((.41, .039, .013))
IVORY = V((1., .866, .662))
COCOA = V((.052, .012, .013))
INK = V((.026, .013, .022))
WHITE = (1., 1., 1.)
PARTS = {}


def z_up(v):
    return V((v[0], -v[2], v[1]))


def smooth(a, b, x):
    t = max(0., min(1., (x - a) / (b - a)))
    return t * t * (3. - 2. * t)


def spot(x, y, w, h, fade=.24):
    return smooth(1 + fade, 1 - fade, math.hypot(x / w, y / h))


def grid(part, name, pivot, cols, rows, point, *, coat=None, tint=WHITE, rough=.85, metal=0.,
         brightness=None, shadow=True, double=False, invert=False, periodic=True):
    vertices, faces, paint, charts = [], [], [], []
    for j in range(rows):
        for i in range(cols):
            u, v = i / (cols if periodic else cols - 1), j / (rows - 1)
            p = V(point(u, v))
            vertices.append(z_up(p))
            if coat:
                paint.append(coat(*p, u, v))
                charts.append(((i + .5) / cols, (j + .5) / rows, 0.))
            else:
                charts.append((u, v, 0.))
            if j and (i < cols - 1 or periodic):
                a, b = j * cols + i, j * cols + ((i + 1) % cols)
                face = (a - cols, b - cols, b, a)
                faces.append(face[::-1] if invert else face)
    data = bpy.data.meshes.new(name)
    data.from_pydata(vertices, [], faces)
    data.update()
    for f in data.polygons:
        f.use_smooth = True
    mesh = bpy.data.objects.new(name, data)
    if part not in PARTS:
        PARTS[part] = bpy.data.collections.new(part)
        bpy.context.scene.collection.children.link(PARTS[part])
    PARTS[part].objects.link(mesh)
    mesh["part"], mesh["pivot"], mesh["columns"] = part, z_up(pivot)[:], cols
    mesh["shadow"], mesh["double"] = shadow, double
    mesh.location = z_up(pivot)
    if brightness is not None:
        mesh["radiance"] = brightness
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*tint, 1.)
    mat.roughness, mat.metallic = rough, metal
    data.materials.append(mat)
    chart = data.attributes.new("Chart", "FLOAT_VECTOR", "POINT")
    for item, value in zip(chart.data, charts):
        item.vector = value
    if paint:
        normals = [v.normal.copy() for v in data.vertices]
        data.color_attributes.new(name="Coat", type="FLOAT_COLOR", domain="POINT")
        data.attributes.new("Length", "FLOAT", "POINT")
        data.attributes.new("Comb", "FLOAT_VECTOR", "POINT")
        attrs = data.attributes
        for k, (color, length, flow) in enumerate(paint):
            attrs["Coat"].data[k].color = (*color, 1.)
            attrs["Length"].data[k].value = max(0., min(1., length))
            n = normals[k]
            tangent = z_up(flow)
            tangent -= n * tangent.dot(n)
            attrs["Comb"].data[k].vector = (n + 1.23*tangent).normalized()
        mat.use_nodes = True
        color = mat.node_tree.nodes.new("ShaderNodeVertexColor")
        color.layer_name = "Coat"
        color.location = (-500, 250)
        mat.node_tree.links.new(color.outputs[0], mat.node_tree.nodes.get("Principled BSDF").inputs["Base Color"])
    return mesh


def ball(center, size, shape=None):
    def point(u, v):
        a, p = (u - .5) * 2 * pi, (.99996 * v - .49998) * pi
        x, y, z = sin(a) * cos(p), sin(p), cos(a) * cos(p)
        x, y, z = shape(x, y, z) if shape else (x, y, z)
        return (center[0] + x * size[0], center[1] + y * size[1], center[2] + z * size[2])
    return point


def tube(path, radius, flat=1.):
    def point(u, v):
        a = u * 2 * pi
        tangent = (V(path(v + .0001)) - V(path(v - .0001))).normalized()
        side = tangent.cross(V((0., 0., 1.))).normalized()
        axis = tangent.cross(side)
        return V(path(v)) + radius(v) * (cos(a) * side + sin(a) * flat * axis)
    return point


def face_shape(x, y, z):
    cheek = exp(-((y + .31) / .38) ** 2)
    x *= 1.02 + .12 * cheek - .06 * y
    if z > 0:
        # Project the muzzle from the same continuous surface as the cheeks.
        z += .218 * exp(-(x / .384) ** 2 - ((y + .247) / .315) ** 2)
        z -= .049 * exp(-((abs(x) - .38) / .18) ** 2 - ((y - .005) / .20) ** 2)
    return x, y, z


def face(x, y, z, u, v):
    a = abs(x)
    front = smooth(.01, .42, z)
    side = 1 if x > 0 else -1
    wave = .013 * sin(22 * x + 9 * y) + .011 * cos(25 * y - 6 * z)
    c = RUST.lerp(PUMPKIN, smooth(.61, -.13, y + .17 * a))
    c = c.lerp(V((.96, .25, .041)), .64 * front * exp(-((a - .46) / .42) ** 2))
    mask = spot(a - .346 + .32 * y, y + .016, .22, .201, .34)
    smudge = spot(a - .42 + .59 * y, y + .176, .099, .273)
    cheek = spot(a - .675 + .15 * y, y + .104 + wave - .032 * sin(9 * x), .193, .269, .19)
    cheek *= smooth(-.16, .29, z)
    brow = spot(a - .328, y - .233 + .33 * (a - .33) - wave * .24, .152, .075, .28)
    muzzle = spot(a, y + .226 + .034 * cos(8 * x) + wave * .57, .423, .225)
    c = c.lerp(IVORY, cheek)
    c = c.lerp(COCOA, max(mask, smudge) * front * .98)
    c = c.lerp(INK, spot(a - .315, y, .136, .147) * front)
    c = c.lerp(IVORY, max(muzzle, brow) * front)
    c = c.lerp(V((.90, .43, .22)), .12 * front * spot(a - .28, y + .22, .14, .07))
    length = .60 + .31 * spot(a - .78, y + .1, .28, .28, .6) + .11 * cheek
    length *= 1. - .81 * front * spot(a - .314, y, .163, .176, .36)
    length *= 1. - .73 * front * spot(a, y + .193, .156, .123, .44)
    length *= 1. - .35 * muzzle * front
    f = smooth(.06, .55, z)
    fan = f * muzzle * smooth(.037, .2, a)
    return c, length, ((1.38 * f + 1.23 * fan) * tanh(9 * x) + .16 * side,
                       -.84 - .75 * fan + 1.24 * f * smooth(-.02, .41, y), -.48)


def ear_shape(side):
    def shape(x, y, z):
        x = x * (1. - .26 * y) + side * y * .41
        if z > 0:
            z -= 1.05 * exp(-1.68 * x * x - 2.2 * y * y)
        return x, y, z
    return shape


def head():
    grid("mask", "Sable mask", HEAD, 136, 85, ball(ORIGIN, (.795, .646, .685), face_shape),
         coat=face, tint=(.54, .48, .47))
    for s in (-1, 1):
        def ear(x, y, z, u, v):
            depth = cos((u - .5) * 2 * pi) * sin(pi * v)
            edge = smooth(.87, .52, depth)
            inner = COCOA.lerp(V((.49, .097, .073)), smooth(.71, 1., depth) * .62)
            color = inner.lerp(IVORY, edge).lerp(RUST, smooth(-.21, -.72, depth))
            return color, .32 + .538 * edge, (s * .33, 1.05, -.45)
        grid("mask", "Tuft " + str(s), HEAD, 54, 41,
             ball((s * .568, .534, -.026), (.244, .312, .154), ear_shape(s)),
             coat=ear, tint=(.64, .62, .6))

    def nose(x, y, z):
        return x * (1 + .38 * y), y, z
    grid("face", "Nose", HEAD, 38, 25, ball((0., -.143, .823), (.091, .058, .048), nose),
         tint=(.036, .015, .022), rough=.365, shadow=False)
    for s in (-1, 1):
        grid("face", "Nostril " + str(s), HEAD, 14, 9, ball((s * .047, -.148, .862), (.013, .008, .004)),
             tint=(.003, .001, .002), rough=1.)
        def curve(t):
            x = t * .112
            return (s * x, -.229 - .03 * sin(t * 3.25) + .01 * t, .84 - .043 * t * t - .033 * t)
        grid("face", "Smile " + str(s), HEAD, 8, 20, tube(curve, lambda t: .009 * (1 - .75 * t)), tint=COCOA)
        for k in range(3):
            def whisker(t):
                return (s * (.23 + .44 * t), -.249 - k * .042 + (.102 - .07 * k) * t - .028 * t * t,
                        .746 - k * .024 + .145 * t - .096 * t * t)
            grid("face", "Filament %d %d" % (s, k), HEAD, 6, 18,
                 tube(whisker, lambda t: .00248 * (1. - t * .395)), tint=(.96, .686, .487),
                 brightness=.54, shadow=False)
    grid("face", "Philtrum", HEAD, 8, 12, tube(lambda t: (0, -.18 - t * .052, .839 + (1 - t) * .008),
                                                lambda t: .0075), tint=COCOA)


def eyes():
    # A convex cornea, concentric iris, pin lights and a lower bounce. The whole part can blink.
    pivot = tuple(V(HEAD) + V(EYE))
    grid("eye", "Rim", pivot, 46, 31, ball(ORIGIN, (.137, .145, .101)), tint=(.015, .004, .008), rough=.24)
    def iris(u, v):
        r = .119 * max(.0001, v)
        return (r * sin(2 * pi * u), r * cos(2 * pi * u) * 1.052, .006 + .101 * sqrt(1 - (r / .137) ** 2))
    def pigment(x, y, z, u, v):
        rays = .76 + .115 * sin(u * 54 * 2*pi + 2*v) + .085 * sin(u * 13 * 2*pi - v)
        amber = V((.24, .077, .035)) * (rays * (.14 + .91 * smooth(.029, -.098, y)))
        pupil = V((.012, .006, .016))
        inner = smooth(.60, .69, v - .052 * cos(2 * pi * u))
        color = pupil.lerp(amber, inner * smooth(1., .858, v))
        color += V((.146, .078, .026)) * (smooth(.63, .77, v) * smooth(.93, .767, v) * smooth(.014, -.112, y))
        color += V((.071, .063, .094)) * smooth(.002, .104, y + .19*x)
        color += V((.18, .15, .14)) * exp(-((x + .044)/.044)**2 - ((y - .049)/.035)**2)
        return color, 0, (0, 0, 1)
    grid("eye", "Burnished iris", pivot, 96, 37, iris, coat=pigment, brightness=.98)
    for i, (x, y, r, strength) in enumerate([(-.04, .048, .023, 2.4), (.015, .061, .008, 1.75),
                                             (.052, -.054, .007, .83)]):
        z = .007 + .101 * sqrt(1 - (x / .137) ** 2 - (y / .145) ** 2)
        grid("eye", "Catchlight " + str(i), pivot, 14, 11, ball((x, y, z), (r, r * 1.07, r * .68)),
             tint=(1., .93, .79) if i != 2 else (.99, .65, .3), brightness=strength, shadow=False)
    for obj in list(PARTS["eye"].objects):
        twin = obj.copy()
        del twin["part"]
        twin.location.x *= -1
        PARTS["eye"].objects.link(twin)

    # Curved eyelids replace the visible corneas while the character leans into a stroke.
    for s in (-1, 1):
        def closed(t):
            a = 2*t-1
            x, y = s*(.314+.113*a), .032-.065*a*a
            # Place the crease just above the coat along the actual cheek.
            v = y/.646
            u = x/(.795*face_shape(1.,v,0.)[0])
            z = .685*face_shape(u,v,sqrt(1-u*u-v*v))[2]
            return (x, y, z+.024+.021*a*a-.682)
        grid("lids", "Closed " + str(s), (0., 1.46, .09), 12, 31,
             tube(closed, lambda t: .003 + .016*max(0., sin(t*pi))**.52),
             tint=(.003, .001, .005), brightness=.63, shadow=False)
    PARTS["lids"].hide_viewport = True


def body():
    def exposed(x, y, z):
        # Interior surfaces share the same paint grid. A soft trim keeps tufts
        # around the contact seams, leaving the hidden triangles without roots.
        a, b, c = abs(x), (y-.667)/.623, (y-.496)/.405
        px = (a-.204)/.196
        inside = min(
            math.hypot(x/(.548*(1-.23*b)),b,(z+.073)/(.474*(1-.16*b))),
            math.hypot((a-.443)/.268,(y-.326)/.296,(z+.043)/.363),
            math.hypot((a-.232)/.197-.19*c,c,(z-.321)/.184+.49*c),
            math.hypot(px,(y-.145)/.11,(z-.507)/.205+.058*cos(px*12)),
            math.hypot((a-.538)/.17,(y-.152)/.127,(z-.233)/.236),
            math.hypot(x/.82,(y-1.46)/.644,(z-.095)/.687))
        return smooth(.82,.977,inside)*smooth(.021,.061,y)

    def bib(x, y, z, u, v):
        c = INK.lerp(RUST, smooth(.45, .86, y - .39 * z))
        c = c.lerp(PUMPKIN, smooth(.13, .63, -z) * .67)
        ruff = spot(x, y - .982, .289, .296, .37) * smooth(.03, .36, z)
        c = c.lerp(IVORY * .48, ruff)
        return c, (.61-.114*ruff)*exposed(x,y,z), (.61*x, -1.25, -.16)
    grid("body", "Coat", ORIGIN, 64, 44,
         ball((0, .667, -.073), (.548, .623, .474),
              lambda x, y, z: (x * (1 - .23 * y), y, z * (1 - .16 * y))), coat=bib, tint=(.36, .32, .34))
    foot_base = {"tint": (.34,.30,.32), "rough": .94}
    for s in (-1, 1):
        def feet(x, y, z, u, v):
            light = smooth(.82, .23, y) * smooth(.34, .65, z)
            toe = smooth(.26,.139,y)
            color = INK.lerp(V((.131, .048, .037)), .19 + .45*light)
            return color, .55*exposed(x,y,z), (s*.28, -1.53, -.22 + .88*toe)
        grid("body", "Haunch " + str(s), ORIGIN, 32, 22,
             ball((s * .443, .326, -.043), (.268, .296, .363)), coat=feet, **foot_base)
        grid("body", "Leg " + str(s), ORIGIN, 32, 22,
             ball((s * .232, .496, .321), (.197, .405, .184), lambda x, y, z: (x + s * .19 * y, y, z - .49 * y)),
             coat=feet, **foot_base)
        grid("body", "Paw " + str(s), ORIGIN, 32, 20,
             ball((s * .204, .145, .507), (.196, .11, .205),
                  lambda x, y, z: (x, y, z - .058 * cos(x * 12))), coat=feet, **foot_base)
        grid("body", "Heel " + str(s), ORIGIN, 29, 20,
             ball((s * .538, .152, .233), (.17, .127, .236)), coat=feet, **foot_base)


def tail():
    def path(t):
        return (.16 + 1.33 * sin(2.19 * t), -.185 + .111 * cos(6.3 * t) + .858 * t ** 3,
                -.23 * sin(5.51 * t) + .475 * t)
    def paint(x, y, z, u, t):
        stripe = smooth(-.25, .30, cos(9.6 * pi * t + .28 * sin(6.28 * u + 2.4 * t)))
        color = V((.19, .034, .019)).lerp(V((.72, .197, .054)), stripe)
        color = color.lerp(IVORY, smooth(.889, .931, t))
        d = (V(path(t + .002)) - V(path(t - .002))).normalized()
        return color, .96 - .37 * smooth(.82, 1., t), d
    grid("tail", "Ring tail", TAIL, 45, 104, tube(path,
         lambda t: (.241 + .039 * sin(t * pi)) * sqrt(max(.00001, 1 - max(0., (t - .857) / .143) ** 2))),
         coat=paint, tint=(.62, .57, .50))


def swatch():
    # This general-purpose sample deliberately has no authored groom channels.
    def roll(x, y, z):
        return (x * (.79 + .21 * y * y), y, z * (.79 + .21 * y * y))
    grid("swatch", "Velvet spool", ORIGIN, 52, 44, ball((0, .934, 0), (.94, .91, .94), roll),
         tint=(.043, .079, .22), rough=.95)
    PARTS["swatch"].hide_viewport = True


def stage():
    def surround(u, v):
        a = 2 * pi * (u - .5)
        return 16 * sin(a), 1.28 + (-37, -14.4, 0, 14.4, 37)[round(4*v)], -16 * cos(a)
    sky = grid("stage", "Twilight", ORIGIN, 193, 5, surround, brightness=.71, shadow=False, periodic=False)
    for sample in sky.data.attributes["Chart"].data:
        sample.vector.y = max(0., min(1., (sample.vector.y - .5)*2 + .5))
    # Lathed lacquer stand with a narrow brushed metal lip.
    profile = [(0.001, -.196), (1.49, -.196), (1.62, -.15), (1.73, -.082), (1.749, -.05),
               (1.747, -.038), (1.727, -.011), (1.67, 0), (1.33, 0), (.001, 0)]

    def lathe(u, v):
        radius, y = profile[round(v * (len(profile) - 1))]
        return .209 + radius * sin(u * 2 * pi), y, radius * cos(u * 2 * pi)
    grid("stage", "Night lacquer", ORIGIN, 148, len(profile), lathe,
           tint=(.017, .013, .03), rough=.865, metal=.58, shadow=False)
    for i, (r, y, width) in enumerate([(1.749, -.059, .008), (1.608, .001, .004), (1.577, .001, .0016)]):
        def rim(u, v):
            radius = r + cos(v * 2 * pi) * width
            return .209 + radius * sin(u * 2 * pi), y + sin(v * 2 * pi) * width, radius * cos(u * 2 * pi)
        grid("stage", "Brass " + str(i), ORIGIN, 160, 8, rim, tint=(.79, .322, .086), rough=.44,
             metal=.56, shadow=False)
    # Five uneven, serrated lobes, folded along the central vein.
    for i, (px, pz, scale, angle) in enumerate([(-.96, .486, .242, .41), (-.795, .769, .136, -1.48),
                                                (1.162, .843, .194, 2.4), (.75, -.91, .208, .12),
                                                (-.681, -.881, .17, -1.71)]):
        def leaf(x,z):
            return (px + scale*(x*cos(angle)-z*sin(angle)),
                    .006 + scale*(.064*abs(z) + .122*x*x + .092*z*z),
                    pz + scale*(x*sin(angle)+z*cos(angle)))
        def petal(u, v):
            a = (u-.5) * 2 * pi
            radius = .20 + max(0., .77 - .144*abs(a)) * (.5 + .5*cos(6.1*a))**1.65 * smooth(2.93, 2.34, abs(a))
            radius *= (.003 + .997*v) * (1. - .12*abs(sin(21*a)))
            return leaf(radius*cos(a), radius*sin(a))
        grid("stage", "Maple " + str(i), ORIGIN, 144, 7, petal, double=True, rough=.76,
             tint=(.512, .041 + ((4*i+1)%5)*.028, .012), shadow=False)
        grid("stage", "Stem " + str(i), ORIGIN, 6, 15,
             tube(lambda t: V(leaf(-.54+t*1.27, -.09*max(0.,1-3*t)**2)) + V((0,.0025,0)),
                  lambda t: scale*(.018-.009*t)), tint=(.76,.195,.043), rough=.8, shadow=False)
    PARTS["stage"].hide_viewport = True


if __name__ == "__main__":
    if "--export" not in sys.argv:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.context.preferences.filepaths.save_version = 0
        head()
        body()
        tail()
        eyes()
        swatch()
        stage()
        for screen in bpy.data.screens:
            for area in screen.areas:
                if area.type == "VIEW_3D":
                    space = area.spaces.active
                    space.shading.color_type = "VERTEX"
                    space.region_3d.view_location = (0., 0., 1.18)
                    space.region_3d.view_distance = 4.34
                    space.region_3d.view_rotation = (.745, .659, -.055, -.105)
        bpy.context.view_layer.update()
        bpy.ops.wm.save_as_mainfile(filepath=str(HERE / "ember.blend"), compress=True)
    export(HERE.parent, {"Twilight": twilight()})

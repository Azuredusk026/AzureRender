"""Bind a modular courier outfit to the reference rig and author secondary motion."""
from copy import deepcopy
import io

import numpy as np
from PIL import Image

from geometry import normals, tangents, unit

PARTS = {
    'woman': ['Head', 'Eyebrows', 'Eyes'],
    'hair': ['Hair_Knot'],
    'ranger': ['Ranger_Arms', 'Ranger_Bracers', 'Ranger_Body', 'Ranger_Belt_1',
               'Ranger_Belt_2', 'Ranger_Feet', 'Ranger_Legs', 'Ranger_Pauldron']
}


def cloth(atlas):
    # Use luminance to retain folds, patina and stitching across dye regions.
    rgb = np.asarray(atlas, dtype=np.float32)
    r, g, b = rgb.transpose(2, 0, 1)
    dye = (np.clip((g-r+1)/8, 0, 1)*np.clip((g-b)/5, 0, 1)*np.clip((148-g)/30, 0, 1))[..., None]
    value = (.25*r+.6*g+.15*b)[..., None]
    teal = value * np.array([.42, 1.42, 1.57]) + [3, 13, 23]
    leather = rgb * [1.25, 1.13, 1.01]
    return Image.fromarray(np.clip(dye*teal + (1-dye)*leather, 0, 255).astype('u1'))


def material(model, source, kind, index):
    item = deepcopy(source.g['materials'][index])
    pbr = item['pbrMetallicRoughness']
    if kind == 'hair':
        pbr['baseColorFactor'] = [.23, .071, .038, 1]
    for obj, key in [(pbr, 'baseColorTexture'), (pbr, 'metallicRoughnessTexture'), (item, 'normalTexture')]:
        if key not in obj:
            continue
        tex = source.g['textures'][obj[key]['index']]
        image = source.g['images'][tex['extensions']['EXT_texture_webp']['source']]
        pixels = Image.open(io.BytesIO(source.raw(image['bufferView']))).convert('RGB')
        if kind == 'ranger' and key == 'baseColorTexture':
            pixels = cloth(pixels)
        if kind == 'woman' and index == 1:
            pixels.thumbnail((256, 256))
        out = io.BytesIO()
        pixels.save(out, format='PNG', compress_level=3)
        obj[key] = model.texture(image['name'], out.getvalue())
    return model.add('materials', item)


def bind_piece(model, name, attrs, indices, mat):
    mesh = model.mesh(name, attrs, indices, mat)
    node = model.add('nodes', dict(name='Courier_'+name, mesh=mesh, skin=0))
    model.g['scenes'][0]['nodes'].append(node)


def fit_soles(attrs, pos):
    # A stiff outsole follows ankle and toe. Fade calf and leaf influence
    # back toward the cuff, preserving the ankle/toe hinge.
    ids = attrs['JOINTS_0'].copy()
    weights = attrs['WEIGHTS_0']
    for ankle in (57, 62):
        for source, target in ((ankle-1, ankle), (ankle+2, ankle+1)):
            for i in np.where((ids == source).any(axis=1) & (pos[:, 1] < .10))[0]:
                origin = np.flatnonzero(ids[i] == source)[0]
                existing = np.flatnonzero(ids[i] == target)
                if not existing.size:
                    if pos[i, 1] <= .035:
                        ids[i, origin] = target
                    continue
                transfer = np.clip((.10-pos[i, 1])/.065, 0, 1)*weights[i, origin]
                weights[i, existing[0]] += transfer
                weights[i, origin] -= transfer
    attrs['JOINTS_0'] = np.where(weights > 0, ids, 0)


def dress(model, inputs, bind, solid_sole):
    for kind, names in PARTS.items():
        source = inputs[kind]
        joints = source.g['skins'][0]['joints']
        target = model.g['skins'][0]['joints']
        if [source.g['nodes'][k]['name'] for k in joints] != [model.g['nodes'][k]['name'] for k in target]:
            raise ValueError('Joint order mismatch in '+kind)
        offsets = bind[:, :3, 3] - np.linalg.inv(source.inverse_bind())[:, :3, 3]
        materials = {}
        for name in names:
            part = next(m for m in source.g['meshes'] if m['name'] == name)['primitives'][0]
            mid = part['material']
            if mid not in materials:
                materials[mid] = material(model, source, kind, mid)
            attrs = {key: source.array(i) for key, i in part['attributes'].items()}
            weights = attrs['WEIGHTS_0']
            weights = weights / weights.sum(axis=1, keepdims=True)
            attrs['WEIGHTS_0'] = weights
            src = attrs['POSITION']
            p = src + np.einsum('ijk,ij->ik', offsets[attrs['JOINTS_0']], weights)
            if name == 'Ranger_Feet':
                # Shape the boot around the ankle without lifting its support plane.
                p[:, 1] += np.clip(1 - src[:, 1]/.14, 0, 1) * (src[:, 1] - .00554 - p[:, 1])
                p[:, 2] -= np.maximum(p[:, 2]-.04, 0)*.22
                if solid_sole:
                    fit_soles(attrs, p)
            if name == 'Head':
                # Tuck the neck panel inside the collar.
                p[:, 2] += np.clip((1.565-p[:, 1])/.085, 0, 1)*.022
            if name == 'Hair_Knot':
                p[:, 0] *= 1.035
                p[:, 2] *= 1.045
            attrs['POSITION'] = p
            attrs['NORMAL'] = unit(attrs['NORMAL'])
            indices = source.array(part['indices'])
            attrs['TANGENT'] = tangents(attrs, indices)
            bind_piece(model, name, attrs, indices, materials[mid])


def path_of(nodes, index):
    parents = {k: i for i, n in enumerate(nodes) for k in n.get('children', [])}
    names = [nodes[index]['name']]
    while index in parents:
        index = parents[index]
        names.append(nodes[index]['name'])
    return '/'.join(reversed(names))


def spring_rig(model, bind):
    skin, nodes = model.g['skins'][0], model.g['nodes']
    worlds = list(bind.astype(float))
    config = dict(schemaVersion=1, resetDistance=.72, chains=[], colliders=[])
    palette = {}
    for name, color in [('chestnut', [.098, .029, .015]), ('copper', [.175, .055, .024]),
                        ('marine', [.018, .144, .20]), ('ivory', [.90, .83, .63]),
                        ('coral', [.77, .145, .062])]:
        palette[name] = model.add('materials', dict(name=name, doubleSided=True,
            pbrMetallicRoughness=dict(baseColorFactor=color+[1], metallicFactor=0, roughnessFactor=.74)))

    def local(joint, point):
        return (np.linalg.inv(worlds[joint]) @ [*point, 1])[:3].round(8).tolist()

    def collider(group, joint, tip, end, radius):
        config['colliders'].append(dict(bone=path_of(nodes, skin['joints'][joint]), group=group,
                                        start=local(joint, tip), end=local(joint, end), radius=radius))

    def chain(name, parent, points, stiffness, damping, inertia, radius, group):
        paths, joints = [], []
        for i, point in enumerate(points):
            node = model.add('nodes', dict(name=f'{name}_{i}', translation=local(parent, point)))
            nodes[skin['joints'][parent]].setdefault('children', []).append(node)
            paths.append(path_of(nodes, node))
            mat = worlds[parent].copy()
            mat[:3, 3] = point
            parent = len(worlds)
            joints.append(parent)
            worlds.append(mat)
            skin['joints'].append(node)
        config['chains'].append(dict(id=name, bones=paths, stiffness=stiffness, damping=damping,
            inertia=inertia, radius=radius, gravity=[0, -2.6, -.85], colliderGroups=[group]))
        return joints

    def strip(name, positions, distances, joints, color, closed=False):
        a = np.array(positions)
        count, width = a.shape[:2]
        triangles = []
        for i in range(count-1):
            for k in range(width if closed else width-1):
                v, w = i*width+k, i*width+(k+1)%width
                triangles.extend([[v, w, w+width], [v, w+width, v+width]])
        triangles = np.array(triangles)
        pos = a.reshape(-1, 3)
        dist = np.repeat(distances, width)
        lo = dist.astype(int)
        hi = np.minimum(lo+1, len(joints)-1)
        frac = dist-lo
        empty = np.zeros_like(dist)
        attrs = dict(POSITION=pos, NORMAL=normals(pos, triangles),
                     JOINTS_0=np.column_stack([np.take(joints, lo), np.where(frac > 0, np.take(joints, hi), 0),
                                               empty, empty]),
                     WEIGHTS_0=np.column_stack([1-frac, frac, empty, empty]))
        bind_piece(model, name, attrs, triangles, palette[color])

    collider('back', 4, [0, 1.27, -.033], [0, 1.48, -.064], .149)
    collider('back', 6, [0, 1.63, -.02], [0, 1.76, -.02], .091)
    collider('seat', 1, [-.09, .95, -.062], [.09, .95, -.062], .12)
    for s, j in [(1, 55), (-1, 60)]:
        collider('seat', j, [s*.114, .93, -.052], [s*.114, .61, -.05], .10)

    pony = np.array([[0, 1.794, -.142], [.009, 1.68, -.226],
                     [.025, 1.561, -.267], [.016, 1.45, -.296], [-.021, 1.342, -.291]])
    locks = chain('ponytail', 6, pony, 75, 13, .57, .042, 'back')
    t = np.arange(9) * np.pi*2 / 9
    for i in range(5):
        angle = i*2*np.pi/5
        rings = []
        lengths = np.arange(9)/2
        for v in lengths:
            factor = v/4
            centre = np.array([np.interp(v, range(5), col) for col in pony.T])
            centre[1] += factor**3 * .016 * (i % 3)
            r = np.interp(v, [0, .8, 2, 3, 4], [.016, .027, .023, .015, .0009])
            centre[0] += np.cos(angle+factor*1.25) * (r+.005)
            centre[2] += np.sin(angle+factor*1.25) * r
            rings.append(centre + np.column_stack([r*np.cos(t), -.25*r*np.sin(t), r*np.sin(t)]))
        strip(f'Lock{i}', rings, lengths, locks, 'copper' if i in (1, 4) else 'chestnut', True)

    # A folded neckerchief with a contrasting rolled edge.
    scarf = []
    t = np.arange(36) * np.pi*2 / 36
    for y, x, z, sag in [(1.556, .086, .085, .005), (1.564, .114, .113, .028),
                          (1.561, .127, .126, .033), (1.535, .132, .136, .048),
                          (1.511, .162, .149, .07), (1.483, .156, .147, .072)]:
        drop = ((1+np.sin(t))/2)**4 * sag
        scarf.append(np.column_stack([x*np.cos(t), y-drop+.007*np.cos(t*3),
                                      z*np.sin(t)-.021+drop*.52]))
    strip('Scarf_edge', scarf[:3], [0]*3, [4], 'ivory', True)
    strip('Scarf', scarf[2:], [0]*4, [4], 'coral', True)
    for s, side in [(1, 'l'), (-1, 'r')]:
        points = [[s*.081, 1.092, -.117], [s*.091, .966, -.227],
                  [s*.105, .847, -.233], [s*.119, .732, -.254]]
        joints = chain('coat_'+side, 1, points, 110, 17, .34, .025, 'seat')
        lengths = [0, .5, 1, 1.5, 2, 2.5, 2.75, 2.85, 3]
        grid = []
        for d in lengths:
            centre = np.array([np.interp(d, range(4), line) for line in np.array(points).T])
            row = []
            for x in np.linspace(-1, 1, 11):
                horizontal = x*(.078+.005*d)
                lift = (x*s+1)*.034*(d/3)**3
                curve = .04*(x*s+1)**2/4 + .006*np.sin(x*6) - .024*np.sin(min(d, 1)*np.pi)
                row.append(centre+[horizontal, lift, curve])
            grid.append(row)
        for a, b, color in [(0, 6, 'marine'), (6, 7, 'ivory'), (7, 8, 'coral')]:
            strip('Hem_'+side+'_'+color, grid[a:b+1], lengths[a:b+1], joints, color)

    skin['inverseBindMatrices'] = model.array(np.linalg.inv(worlds).transpose(0, 2, 1).reshape(-1, 16))
    return config

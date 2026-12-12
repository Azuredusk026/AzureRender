"""Build the self-contained showcase model, rig recipe and metric floor."""
import argparse
from copy import deepcopy
import json
from pathlib import Path

import numpy as np

from geometry import Model
from metric import make_box
from sources import BASE, FILES, REV, baseline, digest, load
from wardrobe import PARTS, dress, path_of, spring_rig


def write(path, value):
    path.write_bytes((json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False)+'\n').encode())


def skeleton(source):
    model = Model()
    doc = model.g
    # Retain joint indices used by the eight animation clips.
    doc['nodes'] = deepcopy(source.g['nodes'][:65])
    armature = model.add('nodes', dict(name='Armature', children=[64]))
    doc['nodes'][50]['children'] = [1, 25, 49]
    doc['scenes'][0]['nodes'] = [armature]
    doc['skins'] = [dict(name='Courier', joints=source.g['skins'][0]['joints'][:65])]
    doc['animations'] = deepcopy(source.g['animations'])
    reindexed = {}
    for clip in doc['animations']:
        for sampler in clip['samplers']:
            for key in ['input', 'output']:
                old = sampler[key]
                if old not in reindexed:
                    reindexed[old] = model.array(source.array(old), bounds=key == 'input')
                sampler[key] = reindexed[old]
    return model


def mapping(model):
    nodes = model.g['nodes']
    names = {'hips': 'pelvis', 'spine': 'spine_01', 'chest': 'spine_02', 'upperChest': 'spine_03',
             'neck': 'neck_01', 'head': 'Head'}
    for side, slug in [('left', '_l'), ('right', '_r')]:
        for label, raw in [('Shoulder', 'clavicle'), ('UpperArm', 'upperarm'), ('LowerArm', 'lowerarm'),
                           ('Hand', 'hand'), ('UpperLeg', 'thigh'), ('LowerLeg', 'calf'),
                           ('Foot', 'foot'), ('Toes', 'ball')]:
            names[side+label] = raw + slug
    by_name = {n['name']: path_of(nodes, i) for i, n in enumerate(nodes)}
    return {k: by_name[v] for k, v in names.items()}


def main(work, size, solid_sole):
    work.mkdir(parents=True, exist_ok=True)
    target = work/('solid' if solid_sole else 'out')
    assets = target/'assets'
    assets.mkdir(parents=True, exist_ok=True)
    make_box(assets/'metric.gltf', size)
    base, recipe, source = baseline()
    body = skeleton(base)
    bind = np.linalg.inv(base.inverse_bind()[:65])
    dress(body, load(work), bind, solid_sole)
    config = spring_rig(body, bind)
    body.save(assets/'courier.glb')
    rig = dict(schemaVersion=1, bones=mapping(body), springBones=config, footPlant=recipe['footPlant'],
               clips=recipe['states'], locomotion=recipe['locomotion'])
    write(target/'rig.json', rig)
    manifest = dict(generator='tools/humanoid_showcase/build.py', revision=1, solidSole=solid_sole,
                    license='CC0-1.0', licenseUrl='https://creativecommons.org/publicdomain/zero/1.0/',
                    author='Quaternius', mirrorLicense=BASE+'ASSETS.md',
                    collections=['https://quaternius.com/packs/universalbasecharacters.html',
                                 'https://quaternius.com/packs/modularcharacteroutfitsfantasy.html'],
                    inputs={k: dict(url=BASE+rel, sha256=sha, parts=PARTS[k])
                            for k, (rel, sha) in FILES.items()},
                    animationSource=dict(commit=REV, file='projects/Core3CShowcase/assets/ranger.glb',
                        sha256=source['ranger.glb']['sha256'],
                        inputs={k: source[k] for k in ['locomotion.glb', 'turn180_l.glb', 'turn180_r.glb']}),
                    adaptation='Female courier, modular clothing, dyed cloth, ponytail, split coat and spring joints',
                    stage=dict(author='AzureRender', dimensionsMetres=size, tileMetres=1,
                               texels=512, minFilter=9987, generatedMipLevels=10),
                    sha256={p.name: digest(p.read_bytes()) for p in [assets/'courier.glb',
                           assets/'metric.gltf', target/'rig.json']})
    write(target/'ASSET-SOURCES.json', manifest)
    print(json.dumps(manifest['sha256']))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path)
    parser.add_argument('--solid-sole', action='store_true', help='Attach the outsole to the ankle and toe')
    parser.add_argument('--size', type=float, nargs=3, default=[14, .38, 27], metavar=('X', 'Y', 'Z'))
    args = parser.parse_args()
    main(args.work, args.size, args.solid_sole)

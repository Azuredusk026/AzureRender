"""Build the CC0 worker variant for the common-skeleton landing test."""
import argparse
from copy import deepcopy
import io
import json
import subprocess
import sys
import tarfile
from pathlib import Path

import numpy as np

PROJECT = Path(__file__).resolve().parent
TOOLS = PROJECT.parents[2] / 'tools' / 'humanoid_showcase'
sys.path.insert(0, str(TOOLS))
from build import skeleton, write
from geometry import Source, tangents, unit
from sources import ARCHIVE_SHA, BASE, DECODER, digest, pinned
from wardrobe import fit_soles, material
from bake_jump import SOURCE, bake, calibrate

PARTS = {
    'man': ('public/models/characters/man.glb',
            '3ba2f287c491467863dff2829a948f6577f0c2769368cf8dd94b9d6a7417c5d2',
            ['Head', 'Eyebrows', 'Eyes']),
    'hair': ('public/models/wear/man/hair.glb',
             'c06b555bbc7f9e53b56d4cca252a52c34a97687f78fe07c236793d4461e58ade',
             ['Hair_Man_SidePart', 'Beard_Short']),
    'peasant': ('public/models/wear/man/peasant.glb',
                '89a029edacd9d7cb43fc2da3d7659731fb939c5c5149d0f7ab4976d292e01312',
                ['Peasant_Body', 'Peasant_Feet', 'Peasant_Legs']),
}


def meshes(work):
    raw = {k: pinned(work / (k+'.glb'), BASE+path, sha) for k, (path, sha, _) in PARTS.items()}
    package = pinned(work / 'meshoptimizer.tgz', DECODER, ARCHIVE_SHA)
    decoder = work / 'decoder.mjs'
    with tarfile.open(fileobj=io.BytesIO(package)) as archive:
        decoder.write_bytes(archive.extractfile('package/meshopt_decoder.module.js').read())
        (work / 'meshoptimizer-LICENSE.md').write_bytes(archive.extractfile('package/LICENSE.md').read())
    subprocess.run(['node', TOOLS / 'unpack.mjs', decoder, *(work/(k+'.glb') for k in raw)], check=True)
    return {k: Source(b, (work/(k+'.glb.bin')).read_bytes()) for k, b in raw.items()}


def dress_worker(model, target_bind, sources):
    nodes = model.g['nodes']
    skin = model.g['skins'][0]
    skin['name'] = 'Worker'
    skin['inverseBindMatrices'] = model.array(target_bind.transpose(0, 2, 1).reshape(-1, 16))
    for kind, source in sources.items():
        names = [source.g['nodes'][n]['name'] for n in source.g['skins'][0]['joints']]
        if names != [nodes[j]['name'] for j in skin['joints']]:
            raise ValueError('Unexpected source rig for '+kind)
        offset = np.linalg.inv(target_bind)[:, :3, 3] - np.linalg.inv(source.inverse_bind())[:, :3, 3]
        materials = {}
        for name in PARTS[kind][2]:
            prim = next(m for m in source.g['meshes'] if m['name'] == name)['primitives'][0]
            mid = prim['material']
            if mid not in materials:
                materials[mid] = material(model, source, kind, mid)
            attrs = {key: source.array(i) for key, i in prim['attributes'].items()}
            weights = attrs['WEIGHTS_0']
            attrs['WEIGHTS_0'] = weights = weights / weights.sum(axis=1, keepdims=True)
            pos = attrs['POSITION'] + np.einsum('ijk,ij->ik', offset[attrs['JOINTS_0']], weights)
            if name == 'Peasant_Feet':
                # Set the sole on the same contact plane as the authored foot probes.
                pos[:, 1] -= pos[:, 1].min() * np.clip(1 - pos[:, 1]/.14, 0, 1)
                fit_soles(attrs, pos)
            attrs.update(POSITION=pos, NORMAL=unit(attrs['NORMAL']))
            indices = source.array(prim['indices'])
            attrs['TANGENT'] = tangents(attrs, indices)
            mesh = model.mesh(name, attrs, indices, materials[mid])
            node = model.add('nodes', dict(name='Worker_'+name, mesh=mesh, skin=0))
            model.g['scenes'][0]['nodes'].append(node)


def gloves(model, courier):
    # This outfit omits forearms and hands. Supply complete arm chains from the same rig.
    doc = courier.g
    parts = [m for m in doc['meshes'] if m['name'] in ('Ranger_Arms', 'Ranger_Bracers')]
    material = deepcopy(doc['materials'][parts[0]['primitives'][0]['material']])
    pbr = material['pbrMetallicRoughness']
    for block, field in ((pbr, 'baseColorTexture'), (pbr, 'metallicRoughnessTexture'),
                         (material, 'normalTexture')):
        image = doc['images'][doc['textures'][block[field]['index']]['source']]
        block[field] = model.texture(image['name'], courier.raw(image['bufferView']))
    mid = model.add('materials', material)
    for part in parts:
        primitive, = part['primitives']
        attrs = {key: courier.array(i) for key, i in primitive['attributes'].items()}
        mesh = model.mesh(part['name'], attrs, courier.array(primitive['indices']), mid)
        node = model.add('nodes', dict(name='Worker_'+part['name'], mesh=mesh, skin=0))
        model.g['scenes'][0]['nodes'].append(node)


def build(work):
    work.mkdir(parents=True, exist_ok=True)
    actions = bake(subprocess.check_output(['git', 'show', SOURCE], cwd=PROJECT))
    manifest = json.loads((PROJECT / 'ASSET-SOURCES.json').read_bytes())
    if digest(actions) != manifest['jumpMotion']['armSwingSha256']:
        raise ValueError('Unexpected action source')
    courier = Source(actions)
    model = skeleton(courier)
    for node in model.g['nodes'][:65]:
        if 'children' in node:
            children = [i for i in node.pop('children') if i < 65]
            if children:
                node['children'] = children
    dress_worker(model, courier.inverse_bind()[:65], meshes(work))
    gloves(model, courier)
    model.save(work / 'worker.glb')
    (work / 'worker.glb').write_bytes(calibrate((work / 'worker.glb').read_bytes()))
    graph = json.loads((PROJECT / 'assets/locomotion.json').read_bytes())
    del graph['springBones']
    graph['inertialization'] = {'schemaVersion': 1}
    write(work / 'worker.json', graph)
    write(work / 'WORKER-SOURCES.json', dict(
        generator='build_worker.py', revision=1, author='Quaternius', license='CC0-1.0',
        collections=manifest['collections'], mirrorLicense=BASE+'ASSETS.md',
        inputs={k: dict(url=BASE+p, sha256=h, parts=parts) for k, (p, h, parts) in PARTS.items()},
        animationSource=dict(recipe='bake_jump.py', sha256=digest(actions), clips=manifest['clips'],
                             licenses='ASSET-SOURCES.json#/animationSource/inputs'),
        armMeshes=['Ranger_Arms', 'Ranger_Bracers'], solePlaneMeters=.0145,
        adaptation='Male worker, 65 joint rig, fitted outfit, solid soles and fitted landing',
        sha256={name: digest((work / name).read_bytes()) for name in ['worker.glb', 'worker.json']}))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path)
    build(parser.parse_args().work)

"""Offline regression checks for generated assets. Run on out/ or solid/."""
import argparse
import base64
import io
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image
from geometry import Source
from sources import baseline, digest
from wardrobe import path_of
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from humanoid_contract import bind_humanoid, parents_from_children


def check_grid(path, size):
    doc = json.loads(path.read_bytes())
    data = base64.b64decode(doc['buffers'][0]['uri'].split(',')[1], validate=True)
    sampler = doc['samplers'][0]
    assert sampler['minFilter'] == 9987 and sampler['wrapS'] == sampler['wrapT'] == 10497

    def view(index):
        v = doc['bufferViews'][index]
        return data[v['byteOffset']:v['byteOffset']+v['byteLength']]

    image = Image.open(io.BytesIO(view(doc['images'][0]['bufferView'])))
    assert image.size == (512, 512)
    image.verify()
    prim = doc['meshes'][0]['primitives'][0]
    pos, uv = [np.frombuffer(view(doc['accessors'][prim['attributes'][name]]['bufferView']), '<f4')
               .reshape(6, 4, dim) for name, dim in [('POSITION', 3), ('TEXCOORD_0', 2)]]
    for p, u in zip(pos * np.array(size)/2, uv):
        np.testing.assert_allclose(np.linalg.norm(p-p[0], axis=1), np.linalg.norm(u-u[0], axis=1),
                                   rtol=1e-6, atol=1e-7)


def check_model(src, rig, solid):
    model = src.g
    joints = model['skins'][0]['joints']
    nodes = model['nodes']
    bound = bind_humanoid(nodes, parents_from_children(nodes), rig)
    assert set(bound.values()) <= set(joints)
    paths = {path_of(nodes, k): k for k in joints}
    assert len(paths) == len(joints) == 78
    assert len(rig['bones']) == 22 and set(rig['bones'].values()) <= paths.keys()
    base, recipe, _ = baseline()
    assert rig['footPlant'] == recipe['footPlant']
    np.testing.assert_allclose(src.inverse_bind()[:65], base.inverse_bind()[:65], atol=1e-6)
    assert len(model['animations']) == len(rig['clips']) == 8
    keys = 0
    for i, ani in enumerate(model['animations']):
        old = base.g['animations'][i]
        assert ani['name'] == rig['clips'][i]['name'] == old['name']
        assert ani['channels'] == old['channels']
        for s, ref in zip(ani['samplers'], old['samplers'], strict=True):
            for which in ['input', 'output']:
                np.testing.assert_array_equal(src.array(s[which]), base.array(ref[which]))
        keys += len(src.array(ani['samplers'][0]['input']))

    spring = rig['springBones']
    moving = set()
    for chain in spring['chains']:
        chain_nodes = [paths[k] for k in chain['bones']]
        assert not set(chain_nodes).intersection(moving)
        for parent, child in zip(chain_nodes, chain_nodes[1:]):
            assert child in nodes[parent]['children']
            assert np.linalg.norm(nodes[child]['translation']) >= .001
        moving.update(chain_nodes)
    for collider in spring['colliders']:
        assert paths[collider['bone']] not in moving
    assert len(moving) == 13 and len(spring['colliders']) == 5
    weighted = set()
    counts = []
    triangles = vertices = 0
    for mesh in model['meshes']:
        p = mesh['primitives'][0]
        attrs = {k: src.array(i) for k, i in p['attributes'].items()}
        pos, ids, w = [attrs[k] for k in ['POSITION', 'JOINTS_0', 'WEIGHTS_0']]
        vertices += len(pos)
        triangles += len(src.array(p['indices']))//3
        assert np.all(np.isfinite(pos)) and np.all(w >= 0) and ids.max() < len(joints)
        np.testing.assert_allclose(w.sum(1), 1, atol=1e-6)
        weighted.update(joints[j] for j in np.unique(ids[w>0]))
        if mesh['name'] != 'Ranger_Feet':
            continue
        rules = rig['footPlant']['soleFootprint']
        for leg in rig['footPlant']['legs']:
            indices = [next(i for i, j in enumerate(joints) if nodes[j]['name'] == name)
                       for name in [leg['joints'][-1], leg['toe']]]
            support = (w*np.isin(ids, indices)).sum(1) >= rules['minimumWeight']
            sole = pos[:, 1] <= pos[support, 1].min()+rules['bindBand']
            counts.append(int(np.sum(sole & support)))
        if solid:
            assert sum(counts) == np.sum(sole)
    assert moving <= weighted
    assert counts == ([98, 98] if solid else [74, 74])
    return dict(clipKeys=keys, vertices=vertices, triangles=triangles, joints=len(joints), soleVertices=counts)


def main(folder):
    manifest = json.loads((folder/'ASSET-SOURCES.json').read_bytes())
    rig = json.loads((folder/'rig.json').read_bytes())
    actor, grid = [folder/'assets'/k for k in ['courier.glb', 'metric.gltf']]
    for path in [actor, grid, folder/'rig.json']:
        assert digest(path.read_bytes()) == manifest['sha256'][path.name]
    check_grid(grid, manifest['stage']['dimensionsMetres'])
    result = check_model(Source(actor.read_bytes()), rig, manifest['solidSole'])
    print(json.dumps(result))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    if not __debug__:
        parser.error('Assertions must be enabled')
    main(parser.parse_args().folder)

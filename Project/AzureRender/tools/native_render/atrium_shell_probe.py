"""Reconstruct source-backed atrium wall, soffit and linear light textures."""
import argparse
import hashlib
import io
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import accessor, digest, read, require
from .atrium_sign_probe import _json
from .atrium_surface_layers import fingerprint, level, linear, pack, srgb

LAYERS = {
    25: ("content-central/mesh-099f3d0b4dec9fd1.glb",
         "f6bff9584d96ee4b13f18fe6daa7f399877f7917a4cac673c7faecd457bfbd1a",
         7048, "a7a2ec05273e5aad16f3ea8cb3f9837d693f3d5c621a7e179785a266c222690c",
         "5accefc428d31ce81cfc739b4d3a51ca64e7031a6193c47efa0d3f2f043992fa",
         (16799, 16822, 16757, 12211)),
    44: ("content-upper/mesh-361e9374fb84251f.glb",
         "6f3a7e616b535d151c7550827ec5e1a461b9f735efe24b2fe7b6a2ca926e1436",
         6458, "add9337d744366fa17bf097eb8756f9ee1b5a0d255129fe9c1b7ecf9b7a60f9e",
         "fce1609fe5e1c6b8c3fc862b546d8e61bd46f626779189b3b7231872c14f4fad",
         (26038, 16805)),
    40: ("content-upper/mesh-6ba515726bf47864.glb",
         "205b7b0ed396a6c25558a6e81adeb9830958a34e4cc9a107b4d296e10d60e052",
         5603, "f8e8d0730069924e9fa2edaadc99b461a9be15f539ccdf43a841f9f697e5c01b",
         "8f43bef6fa7f961e2cd8937301b2b8738f776d695c6f9823b83a6ecfab6ddc18",
         (22955, 22929)),
}
TEXTURES = {
    16799: "ad7cb98fcf3464fd093256f59eb6527e0de3fb7f37acf45f86903eb3b56a705f",
    16822: "e9ce56e467dcb9eee23dcc1a9dcbd8deab4dba0affcd5905b9b0d78589181264",
    16757: "9ae90e5082538b2759e4e29e9e2a80bb176295e20deddf4bbb09910d76275bae",
    12211: "b6a68fca414e3a8fd3af57969572f8addcf8273531589a5dca62064835af88d6",
    26038: "ab258ee6bf409992a4dc528f0b2ee5c2318ad12edb15a22e2b394f3d2e422961",
    16805: "7911a3ad89e28e4acb1c7c82322c7bf20935916bf719ada45f732f329791971f",
    22955: "18c3318105b255e699307736e30bac1bf06e8213919fb8538f018dcf1d9425db",
    22929: "ac46981baa8e90542caccbc2474d3e0758f9c9e7e043563d056e92056b2bd50f",
}


def inspect(folder, owner):
    _, _, event, program, material_hash, slots = LAYERS[owner]
    proof = read(folder / "receipt.json")
    require(proof["status"] == "passed" and proof["frame"] == 3534, "Unexpected replay")
    row = proof["shaders"][str(owner)]
    stage = row["stages"][f"{event}-ps"]
    require(row["owner"] == owner and row["event"] == event and stage["binary"] == program,
            "Unexpected pixel shader")
    index = "2" if owner == 44 else "3"
    name, h, size = stage["buffers"][index]
    path = folder / f"{event}-ps-{index}.bin"
    require(name == path.name and path.resolve().parent == folder.resolve() and h == material_hash
            and size == path.stat().st_size and size % 16 == 0 and digest(path) == h, "Unexpected constants")
    side = 1024 if owner == 40 else 2048
    for number, resource in enumerate(slots):
        fmt = "BC7_SRGB" if number == 0 else "BC7_UNORM"
        table = proof["textures"][str(resource)]
        require(stage["resources"][str(number)] == [str(resource), fmt, side, side, side.bit_length(), 0]
                and fingerprint(table) == TEXTURES[resource], "Changed texture binding")
        for i, entry in enumerate(table["mips"]):
            path0 = folder / f"{resource}-{i}.dat"
            require(entry["name"] == path0.name and path0.resolve().parent == folder.resolve()
                    and entry["length"] == path0.stat().st_size == max(4, side >> i)**2
                    and entry["sha256"] == digest(path0), "Corrupt optical level")
    return np.fromfile(path, "<f4").reshape(-1, 4), slots, side


def unpack(values):
    xy = values[..., :2]*2-1
    xy[np.abs(xy) < .012] = 0
    z = np.maximum(np.sqrt(np.maximum(1-(xy*xy).sum(-1), 0)), 1/2048)
    return np.concatenate((xy, z[..., None]), axis=-1)


def channels(color, packed, cb, secondary=None):
    """Compose linear color, roughness, metallic and reoriented tangent normals."""
    require(color.shape == packed.shape and color.shape[-1] == 4 and np.isfinite(cb).all()
            and cb[0, 0] == 1 and cb[3, 3] == 1 and cb[4, 0] == 0, "Invalid layer input")
    rgb = np.clip(color[..., :3]*cb[8, :3]*cb[4, 2], 0, 1)
    metallic = color[..., 3].copy()
    rough = cb[0, 2]+(cb[0, 3]-cb[0, 2])*packed[..., 2]
    n = unpack(packed)
    if secondary is not None:
        mask, detail = secondary
        require(mask.shape == detail.shape == packed.shape and cb.shape == (36, 4)
                and cb[22, 0] == cb[23, 2] == cb[26, 0] == 1 and cb[22, 1] == 0
                and not np.any(cb[32:34, 3]) and cb[28, 2] == 0, "Unsupported detail mapping")
        weight = mask[..., 2]*cb[34, 3]
        rgb += (cb[34, :3]-rgb)*weight[..., None]
        rough += (detail[..., 2]-rough)*cb[22, 3]
        rough += (cb[27, 3]-rough)*weight
        metallic *= 1-weight
        detail_normal = unpack(detail)
        detail_normal[..., :2] *= -cb[22, 2]
        n[..., 2] += 1
        n = n*((n*detail_normal).sum(-1)/n[..., 2])[..., None]-detail_normal
    n[..., 1] *= -1
    n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1.e-8)
    return rgb, rough, metallic, n


def strip_emission(packed, cb):
    require(cb.shape == (27, 4) and cb[26, 1] == 3 and cb[22, 1] == 1,
            "Unexpected light mask")
    mask = np.clip((packed[..., 3:4]-.05)/.9, 0, 1)
    return mask*cb[24, :3]*cb[26, 0]


def preserve_basis(position, normal, uv, faces):
    """Preserve the UV0 tangent frame when only texture lookup uses UV1."""
    require(position.shape == normal.shape == (len(uv), 3) and uv.shape[1] == 2
            and faces.shape[1] == 3 and faces.min() >= 0 and faces.max() < len(uv)
            and all(np.isfinite(x).all() for x in (position, normal, uv)), "Invalid basis streams")
    edges = position[faces[:, 1:]]-position[faces[:, :1]]
    diff = uv[faces[:, 1:]]-uv[faces[:, :1]]
    denom = diff[:, 0, 0]*diff[:, 1, 1]-diff[:, 1, 0]*diff[:, 0, 1]
    valid = np.abs(denom) >= 1.e-8
    inverse = np.divide(1., denom, out=np.zeros_like(denom), where=valid)
    tu = (edges[:, 0]*diff[:, 1, 1:]-edges[:, 1]*diff[:, 0, 1:])*inverse[:, None]
    tv = (edges[:, 1]*diff[:, 0, :1]-edges[:, 0]*diff[:, 1, :1])*inverse[:, None]
    tangent, bitangent = np.zeros_like(position), np.zeros_like(position)
    np.add.at(tangent, faces.ravel(), np.repeat(tu, 3, axis=0))
    np.add.at(bitangent, faces.ravel(), np.repeat(tv, 3, axis=0))
    tangent -= (normal*tangent).sum(1, keepdims=True)*normal
    fallback = np.linalg.norm(tangent, axis=1) < 1.e-8
    axes = np.eye(3)[(np.abs(normal[fallback, 0]) >= .9).astype(int)]
    tangent[fallback] = axes-(axes*normal[fallback]).sum(1, keepdims=True)*normal[fallback]
    length = np.linalg.norm(tangent, axis=1, keepdims=True)
    require(np.isfinite(length).all() and length.min() > 1.e-8, "Invalid tangent")
    tangent /= length
    sign = np.where((np.cross(normal, tangent)*bitangent).sum(1) < 0, -1., 1.)
    sign[fallback] = 1
    return np.column_stack((tangent, sign)).astype("<f4")


def textures(folder, owner):
    cb, ids, side = inspect(folder, owner)
    # A single-coordinate PBR receiver can retain the detail layer at full
    # resolution. The base of this wall is almost uniform, so use its authored
    # coarsest mip. This approximation is restricted to this source binding.
    wall = owner == 25
    def load(i, mip=0):
        return level(folder, ids[i], mip, side)
    base, normal = [load(i, 11 if wall else 0) for i in range(2)]
    if wall:
        mask, detail = load(2), load(3)
        base = np.broadcast_to(base, mask.shape)
        normal = np.broadcast_to(normal, mask.shape)
    images = [np.full((side, side, 4), 255, np.uint8) for _ in range(4 if owner == 40 else 3)]
    for start in range(0, side, 64):
        span = slice(start, start+64)
        al = base[span].astype("f")/255
        al[..., :3] = linear(al[..., :3])
        nr = normal[span].astype("f")/255
        extra = (mask[span].astype("f")/255, detail[span].astype("f")/255) if wall else None
        color, rough, metal, n = channels(al, nr, cb, extra)
        values = [srgb(color), .5+.5*n, np.stack((np.ones_like(rough), rough, metal), axis=-1)]
        if owner == 40:
            values.append(srgb(strip_emission(nr, cb)/cb[24, :3].max()))
        for image, value in zip(images, values, strict=True):
            image[span, :, :3] = np.rint(value.clip(0, 1)*255).astype(np.uint8)
    return images, cb


def rebuild(project, folder, owner):
    key, before, event, _, constants, slots = LAYERS[owner]
    path = project / key
    require(digest(path) == before, "Source asset changed")
    doc, chunks = read_glb(path)
    raw, = [data for kind, data in chunks if kind == 0x004E4942]
    binary = bytearray(raw)
    primitive, = doc["meshes"][0]["primitives"]
    material, = doc["materials"]
    images, cb = textures(folder, owner)
    uv_set = int(owner == 25)
    attrs = primitive["attributes"]
    tangent_hash = None

    def append(data, **fields):
        binary.extend(b"\0"*(-len(binary) % 4))
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(data), **fields))
        binary.extend(data)
        return len(doc["bufferViews"])-1

    if uv_set:
        require("TANGENT" not in attrs and "TEXCOORD_1" in attrs, "Unexpected tangent source")
        faces = accessor(doc, raw, primitive["indices"]).reshape(-1, 3)
        basis = preserve_basis(*(accessor(doc, raw, attrs[field]) for field in
                                 ("POSITION", "NORMAL", "TEXCOORD_0")), faces)
        view = append(basis.tobytes(), target=34962)
        attrs["TANGENT"] = len(doc["accessors"])
        doc["accessors"].append(dict(bufferView=view, componentType=5126, count=len(basis), type="VEC4"))
        tangent_hash = hashlib.sha256(basis.tobytes()).hexdigest()

    # Retain the original vertex and index data. All four references must use
    # the same UV set in the target PBR material, including black emission.
    refs = []
    for image in images:
        buffer = io.BytesIO()
        Image.fromarray(image).save(buffer, format="PNG", compress_level=2)
        refs.append(dict(index=len(doc["textures"]), texCoord=uv_set))
        doc["textures"].append(dict(source=len(doc["images"]), sampler=0))
        doc["images"].append(dict(mimeType="image/png", bufferView=append(buffer.getvalue())))
    material["pbrMetallicRoughness"] = dict(baseColorTexture=refs[0], metallicRoughnessTexture=refs[2])
    material["normalTexture"] = refs[1]
    if owner == 40:
        material["emissiveTexture"] = refs[3]
        material["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"] = float(cb[24, :3].max())
    else:
        material["emissiveTexture"]["texCoord"] = uv_set
    data = pack(doc, binary)
    return data, dict(owner=owner, path=key, source=before, event=event, constants=constants, textureIds=slots,
                      texCoord=uv_set, baseMip=11 if uv_set else 0, tangent=tangent_hash,
                      output=hashlib.sha256(data).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("project", "source", "destination"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--owners", nargs="+", type=int, choices=sorted(LAYERS), default=sorted(LAYERS))
    args = parser.parse_args()
    require(len(set(args.owners)) == len(args.owners), "Duplicate owner")
    args.destination.mkdir(parents=True, exist_ok=False)
    rows = []
    for owner in args.owners:
        data, row = rebuild(args.project, args.source, owner)
        out = args.destination / row["path"]
        out.parent.mkdir(parents=True, exist_ok=True)
        with out.open("xb") as stream:
            stream.write(data)
        rows.append(row)
    (args.destination / "receipt.json").write_bytes(_json(dict(replay=digest(args.source/"receipt.json"),
                                                               assets=rows)))


if __name__ == "__main__":
    main()

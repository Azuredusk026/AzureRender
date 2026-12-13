"""Prepare per-light character ramps in a staged full-body portrait package."""

import argparse
from io import BytesIO
import json
from pathlib import Path
import uuid

from PIL import Image

from tools.npr_room.room_night import digest
from tools.npr_room.room_relight import BODY, FACE, OUTFIT, apply, encode, material_path


# Keep the shared skin response and select fabric independently.
SURFACES = {FACE: ("skin", .56), BODY: ("skin", .56), OUTFIT: ("fabric", .60)}
DIFFUSE_SCALE = .68  # mesh.frag, toonWeight == 1


def angular_ramp(border):
    """Average max(0,N.L) over each band of a uniform angular distribution."""
    if type(border) not in (int, float) or not .5 <= border <= DIFFUSE_SCALE:
        raise ValueError("Border is outside the representable two-band range")
    split = 2*border - 1
    low = split**2 / (2*(1+split))
    high = (1+split)/2
    row = Image.new("RGBA", (256, 1))
    row.putdata([(round(255*(low if i/255 < border else high)/DIFFUSE_SCALE),)*3 + (255,)
                 for i in range(256)])
    output = BytesIO()
    row.save(output, format="PNG")
    return output.getvalue()


def plan(assets):
    root = assets.resolve(strict=True)
    changes = {}

    def read(path):
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError(f"Unowned input: {path}")
        return path.read_bytes() if path.exists() else None

    for identity, (kind, border) in SURFACES.items():
        path = material_path(root, identity)
        meta = Path(str(path) + ".azmeta")
        source, original = read(path), read(meta)
        if not source or not original:
            raise ValueError(f"Missing character material or metadata: {path}")
        doc, record = json.loads(source), json.loads(original)
        surface, = doc["surface"]["materials"]
        profile = surface["extras"]["azureRenderMaterial"]
        textures = doc["textures"]
        ramp = str(uuid.uuid5(uuid.NAMESPACE_URL, f"azure:angular-band:{border}"))
        current = profile["class"] == kind
        count = 2 if current else 3
        if (record["id"] != identity or profile["schemaVersion"] != 2
                or profile["features"] != ["diffuse-ramp"]
                or profile["styleParameters"] != [1, 1, 0, 0]
                or profile["diffuseRamp"]["texture"] != 1
                or surface["pbrMetallicRoughness"]["baseColorTexture"]["index"] != 0
                or set(textures) != {str(i) for i in range(count)}
                or doc["surface"]["textures"] != [{"source": i} for i in range(count)]
                or textures["1"]["usage"] != "linear"
                or sorted(record["dependencies"]) != sorted(t["asset"] for t in textures.values())):
            raise ValueError(f"Unexpected character material layout: {path}")
        if current:
            if ("nprDiffuse" in profile or "shadowColorLut" in profile
                    or textures["1"]["asset"] != ramp):
                raise ValueError(f"Conflicting character ramp: {path}")
        else:
            if (profile["class"] != "generic" or profile["shadowColorLut"]["texture"] != 2
                    or profile["nprDiffuse"] != dict(schemaVersion=1, shadowScale=1,
                        lightingInputs="host-scene-radiance", shadowMask="none", baseAo="one",
                        mainRamp=dict(schemaVersion=1, bias=0))):
                raise ValueError(f"Expected the full-body per-light input: {path}")
            del profile["nprDiffuse"], profile["shadowColorLut"], textures["2"]
            doc["surface"]["textures"].pop()
            profile["class"] = kind
            textures["1"]["asset"] = ramp
            record["dependencies"] = sorted(t["asset"] for t in textures.values())
            changes[path] = source, encode(doc)
            changes[meta] = original, encode(record)

        image = material_path(root, ramp).with_suffix(".png")
        metadata = encode(dict(id=ramp, schemaVersion=1, dependencies=[],
                               settings=dict(retainSourceSnapshot=False)))
        for target, content in ((image, angular_ramp(border)), (Path(str(image)+".azmeta"), metadata)):
            value = read(target)
            if value is None:
                changes[target] = None, content
            elif value != content:
                raise ValueError(f"Conflicting angular ramp asset: {target}")
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))

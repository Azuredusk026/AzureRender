"""保存制作输入、生成器版本和静态网格摘要。仅显式传入 --write 时重写清单。"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

HERE = Path(__file__).resolve().parent
PARTS = ("body", "mask", "tail", "eye", "lids", "face", "stage", "swatch")
PAINTED = {"body", "mask", "tail"}
RECORD = HERE / "assets.json"


def checksum(path):
    content = path.read_bytes()
    if path.suffix == ".py":
        content = content.replace(b"\r\n", b"\n")
    return hashlib.sha256(content).hexdigest()


def check(part):
    path = HERE.parent / "assets" / f"{part}.glb"
    data = path.read_bytes()
    magic, version, size, length, chunk = struct.unpack_from("<4sIII4s", data)
    if (magic, version, size, chunk) != (b"glTF", 2, len(data), b"JSON"):
        raise ValueError(f"GLB 文件头无效，部件 {part}")
    doc = json.loads(data[20:20 + length])
    binary = memoryview(data)[28 + length:]

    def unpack(index, fmt):
        acc = doc["accessors"][index]
        view = doc["bufferViews"][acc["bufferView"]]
        start = view["byteOffset"] + acc.get("byteOffset", 0)
        return struct.iter_unpack(fmt, binary[start:view["byteOffset"] + view["byteLength"]])

    vertices = triangles = 0
    for prim in doc["meshes"][0]["primitives"]:
        attrs = prim["attributes"]
        if part == "lids":
            p = doc["accessors"][attrs["POSITION"]]
            if any(abs(v)>limit for key in ("min","max") for v,limit in zip(p[key],(.45,.08,.17))):
                raise ValueError("闭眼弧线偏离头部局部原点")
        if part in PAINTED and not {"TEXCOORD_1", "COLOR_0"} <= attrs.keys():
            raise ValueError(f"缺少毛发通道，部件 {part}")
        if part == "swatch" and "TEXCOORD_1" in attrs:
            raise ValueError("绒样须使用普通网格")
        count = doc["accessors"][attrs["POSITION"]]["count"]
        if not all(doc["accessors"][index]["count"] == count for index in attrs.values()):
            raise ValueError(f"顶点属性数量不符，部件 {part}")
        if "COLOR_0" in attrs:
            u = [v[0] for v in unpack(attrs["TEXCOORD_0"], "<ff")]
            indices = prim["indices"]
            fmt = "<HHH" if doc["accessors"][indices]["componentType"] == 5123 else "<III"
            for a, b, c in unpack(indices, fmt):
                if max(u[a], u[b], u[c]) - min(u[a], u[b], u[c]) > .2:
                    raise ValueError(f"颜色图接缝跨越了非相邻像素，部件 {part}")
        vertices += count
        triangles += doc["accessors"][prim["indices"]]["count"] // 3
    return {"generator": doc["asset"]["generator"], "triangles": triangles, "vertices": vertices,
            "bytes": size, "sha256": checksum(path)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    files = ("ember.blend", "panda.py", "export_mesh.py", "grove.py")
    manifest = {"schemaVersion": 1, "inputs": {name: checksum(HERE / name) for name in files},
                "outputs": {part + ".glb": check(part) for part in PARTS}}
    if args.write:
        RECORD.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    elif json.loads(RECORD.read_text(encoding="utf-8")) != manifest:
        raise ValueError("制作输入或导出网格有变化，请复核导出并更新清单")
    print("Verified", len(PARTS), "static parts")


if __name__ == "__main__":
    main()

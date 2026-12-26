"""复拍穿水段的水面分类和浮标材质标记，区分护圈阴影与界面黑缝。"""
import argparse
from pathlib import Path

from capture_variants import capture, change, read, replay, script, stage, write
from observatory_film import digest, project_inputs, require

WATERLINE = range(268, 289)
BUOY = "assets/navigation-buoy.gltf"
LEVEL = "assets/underwater.azurelevel"


def signal(model):
    """只改变浮标自发光。保留原网格、表面纹理、法线、粗糙度与姿态。"""
    require(len(model["materials"]) == 1, "需要浮标的单一共享材质")
    material = model["materials"][0]
    require("emissiveTexture" in material, "缺少浮标的自发光纹理")
    del material["emissiveTexture"]
    material["emissiveFactor"] = [1., 0., 1.]


def photograph(run, folder, parity, player):
    """截图命令间隔至少两步，按模拟帧的奇偶分组。"""
    frames = list(WATERLINE[parity::2])
    group = folder / str(parity)
    if not (group / "boundary/checksums.json").exists():
        capture(run, group, player, "boundary", frames, 1920)
    root = group / "buoy"
    project, source = stage(run, root, frames)
    model = read(project / BUOY)
    signal(model)
    write(project / BUOY, model)
    replay(root, player, source, frames, 1920, script(frames))


def controls(folder, proof, report, project):
    """仅接受同机位、同运行时且只改指定参数的实拍图。"""
    expected = {BUOY: read(project / BUOY), LEVEL: read(project / LEVEL)}
    signal(expected[BUOY])
    change(expected[LEVEL], "boundary")
    result = {}
    for parity in (0, 1):
        frames = list(WATERLINE[parity::2])
        for mode, asset in (("boundary", LEVEL), ("buoy", BUOY)):
            root = folder / str(parity) / mode
            info = read(root / "inputs.json")
            require(info["width"] == 1920 and info["frames"] == frames and not info["coaxial"]
                    and all(info[k] == proof["inputs"][k] for k in ("source", "player", "shaders")),
                    "穿水对照的输入或帧号不同")
            copy = root / "project"
            files = project_inputs(copy)
            require(files == info["project"] == {**proof["inputs"]["project"], asset: digest(copy / asset)}
                    and read(copy / asset) == expected[asset], "穿水对照超出指定改动")
            rows = read(root / "runtime.json")["routeFrames"]
            require(len(rows) == frames[-1]+3 and rows == report["routeFrames"][:len(rows)]
                    and read(root / "validation.json")["passed"], "穿水对照采集或相机时钟不符")
            hashes = read(root / "checksums.json")
            for key in frames:
                path = root / "captures" / f"view-{key:04d}.png"
                require(digest(path) == hashes[path.name], "穿水对照原图改变")
                result.setdefault(key, {})[mode] = path
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--parity", type=int, choices=(0, 1), required=True)
    args = parser.parse_args()
    run = args.run.resolve()
    photograph(run, run / "waterline", args.parity, args.player.resolve())

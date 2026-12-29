"""比较按压、持续吹风和未施力三个回放的同帧差异。"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image

from reel import ENGINE, digest, require, write
from stability import read


def pixels(folder, shot):
    path=folder/"captures"/(shot+".png")
    require(digest(path)==read(folder/"pictures.json")[shot],"采集图摘要变化")
    with Image.open(path) as image:
        require(image.size==(1920,1080),"交互对照使用完整尺寸")
        return np.asarray(image)[...,:3].astype(np.int16)


def compare(base):
    ref=base/"control"
    original=read(ref/"inputs.json")
    result={}
    for key in ["pet","air"]:
        target=base/key
        current=read(target/"inputs.json")
        for field in ("player","shaders","project","libraries","shots"):
            require(current[field]==original[field],"交互回放输入不一致 "+field)
        row={}
        for shot in ("before","during","after"):
            delta=np.amax(np.abs(pixels(target,shot)-pixels(ref,shot)),axis=2)
            row[shot]={"meanMaxChannel":float(delta.mean()),"over8":int(np.sum(delta>8)),
                       "max":int(delta.max())}
        require(row["before"]["over8"]==0,"施力前画面不同")
        require(row["during"]["over8"]>1000,"画面未响应 "+key)
        if key=="pet":
            require(row["after"]["meanMaxChannel"]<row["during"]["meanMaxChannel"]*.1,
                    "松开后画面未接近对照组")
        else:
            require(row["after"]["over8"]>1000,"持续吹风未生效")
        result[key]=row
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    args=parser.parse_args()
    task=args.run.resolve()
    require(task.parent==(ENGINE/"build/runs").resolve() and (task/"budget.json").is_file(),"请指定受管任务")
    folder=(task/"plates"/args.name).resolve()
    require(folder.parent==task/"plates","请指定采集目录名")
    result=compare(folder)
    write(folder/"response.json",result)
    print(result)


if __name__=="__main__":
    main()

"""离线检查两个 Player 工程的资源关系、采样规模、UI 和关卡数值。"""
from pathlib import Path
import json
import math
import re
import sys
import xml.etree.ElementTree as ET

from replay_plan import ROUND, ROUTES, schedule, script, strokes

ROOT=Path(__file__).resolve().parents[2]/"projects/ember-grove"
ASSETS=ROOT/"assets"
sys.path.insert(0,str(ROOT/"authoring"))
from manifest import PARTS, check, checksum


def verify(condition, label):
    if not condition:
        raise ValueError(label)


def read(path):
    return json.loads(path.read_bytes())


def asset(path):
    verify(path.startswith("assets:/") and ".." not in path,"无效工程资产路径")
    target=(ASSETS/path[8:]).resolve()
    verify(target.parent==ASSETS and target.is_file(),path)
    return target


def project(manifest, mapped):
    info=read(ROOT/manifest)
    scene=read(asset(info["startupScene"]))
    render=scene["renderSettings"]
    verify(render["featureIds"]==["mesh.strands"] and render["pipelineId"]=="character","渲染特性缺失")
    verify(render["antiAliasing"]==3 and render["bloomEnabled"],"演示的时序重建或辉光未启用")
    verify(render["cameraNear"] < render["shadowDistance"] <= render["cameraFar"],"阴影视锥超出范围")
    for light in scene["lights"]:
        verify(abs(math.hypot(*light["shape"]["direction"])-1)<1e-5,light["id"])
    meshes={spec["id"]:asset(spec["asset"]) for spec in scene["resources"]}
    verify(len(meshes)==len(scene["resources"]),"资源重名")
    ids={node["id"] for node in scene["nodes"]}
    verify(len(ids)==len(scene["nodes"]),"节点重名")
    surfaces=[]
    for node in scene["nodes"]:
        fields=node["components"]
        if "parentId" in node:
            verify(node["parentId"] in ids,node["id"])
        if node.get("resourceId"):
            verify(node["resourceId"] in meshes,node["id"])
        if "azure.mesh-strands" in fields:
            surface=fields["azure.mesh-strands"]["data"]
            verify(surface["groomMap"]==mapped and node["resourceId"] in meshes,"生长面配置不一致")
            verify(surface["enabled"] and surface["view"]==0 and surface["reveal"]==1,"初始图层")
            surfaces.append(surface)
        if "azure.camera" in fields:
            camera=fields["azure.camera"]["data"]
            verify((camera["nearPlane"],camera["farPlane"])==(render["cameraNear"],render["cameraFar"]),"镜头裁剪不一致")
    verify(len(surfaces)==(3 if mapped else 1),"生长面数量")
    if mapped:
        verify({n["id"] for n in scene["nodes"] if "azure.mesh-strands" in n["components"]}
               =={"body","tail","mask"},"角色生长面")
        verify({"eye-l","eye-r","lids","camera"}<=ids,"五官或相机缺失")
        verify(sum(s["capacity"] for s in surfaces)==524288,"最高档毛根数")
        verify(sum(s["guides"] for s in surfaces)==2560,"引导丝数")
        verify(sum(s["density"]*s["capacity"] for s in surfaces)==262144,"默认毛根数")
        ui=ET.parse(ASSETS/"studio.rml")
        controls=[e.get("id") for e in ui.iter() if e.get("id")]
        verify(len(set(controls))==len(controls),"界面控件重名")
        lua=(ASSETS/"studio.lua").read_text(encoding="utf-8")
        verify(set(re.findall(r'find\("([^"]+)',lua))<=ids,"脚本引用了不存在的节点")
        verify(set(re.findall(r'ui_\w+\("([^"]+)',lua))<=set(controls),"脚本引用了不存在的控件")
        actions=set(info["runtime"]["input"])
        keys=[key for group in info["runtime"]["input"].values() for key in group]
        verify(len(keys)==len(set(keys)),"按键冲突")
        verify({"id":"viewport-pointer","config":{"node":"camera"}} in info["runtime"]["systems"],
               "镜头脚本缺少视口指针服务")
        for e in ui.iter():
            if e.get("data-action"):
                verify(e.get("data-action") in actions,e.get("id"))
        verify(set(re.findall(r'(?:pressed|action)\("([^"]+)',lua))<=actions,"脚本引用了不存在的动作")
        verify({"release","roots","guides","base","matte","tangent"}<=actions,"缺少分层热键")
        for negative,positive in re.findall(r'axis\("([^"]+)","([^"]+)"\)',lua):
            verify({negative,positive}<=actions,"缺少方向按键")
    else:
        verify(not info["runtime"]["systems"] and all("azure.script" not in n["components"] for n in scene["nodes"]),
               "样件应独立于角色系统和脚本")
    print(scene["id"], len(meshes), "meshes,", len(surfaces), "growth surfaces")


def input_timelines():
    bindings = read(ROOT/"project.azureproject")["runtime"]["input"]
    for mode in ROUTES:
        keys = schedule(mode, 100)
        verify(all(bindings.get(k) for frame,k in keys), "回放动作缺少绑定")
        verify(all(b[0]-a[0]>=2 for a,b in zip(keys,keys[1:])), "按键尚未释放")
        if mode == "session":
            verify([f for f,k in keys if k=="play"]==[100+i*ROUND for i in range(3)], "连续演示起点")
            verify(keys[-1][0]+1<100+3*ROUND, "末次复位超出采样范围")
    for count in (180, 299, 300, 301, 1800):
        steps = strokes(101, count+98)["steps"]
        waits = [s["equals"] for s in steps if s["op"]=="wait-until"]
        events = [s["event"] for s in steps if s["op"]=="input"]
        verify(len(events)==len(waits) and sum(not p["down"] for p in events)==3, "三次松手")
        verify(waits[0]==100 and waits[-1]<count+97, "抚摸不在采样帧内")
        verify(all(b-a>=3 for a,b in zip(waits,waits[1:])), "输入之间须留出等待帧")
    try:
        script({173:"a",174:"b"}, {}, 1920, 1080)
    except ValueError:
        return
    raise AssertionError("同一帧不能既发出事件又等待下一次输入")


if __name__=="__main__":
    data=read(ROOT/"authoring/assets.json")
    verify(set(data["outputs"])=={part+".glb" for part in PARTS},"资源清单不完整")
    for name,sha in data["inputs"].items():
        verify(sha==checksum(ROOT/"authoring"/name),name)
    for name,model in data["outputs"].items():
        verify(check(Path(name).stem)==model,name)
    files=[p for p in ASSETS.iterdir() if p.is_file() and p.suffix!=".azmeta"]
    verify(len(set(read(p.with_name(p.name+".azmeta"))["id"] for p in files))==len(files),"资产标识重复")
    project("project.azureproject",True)
    project("swatch.azureproject",False)
    input_timelines()

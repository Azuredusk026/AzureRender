"""用 Player 同版 Lua 5.4 预演鱼群，使用关卡初始锚链形状与反射属性。"""
import argparse
import ctypes as c
import json
from pathlib import Path
import re

import numpy as np


ASSETS = Path(__file__).resolve().parents[2] / "projects/OceanCloudsMesh/assets"


def lua_eval(path, text):
    lib = c.CDLL(str(Path(path).resolve()))

    def api(name, ret, *args):
        fn = getattr(lib, name)
        fn.argtypes, fn.restype = args, ret
        return fn

    ptr, raw, number, index = c.c_void_p, c.c_char_p, c.c_size_t, c.c_int
    create = api("luaL_newstate", ptr)
    close = api("lua_close", None, ptr)
    load = api("luaL_loadbufferx", index, ptr, raw, number, raw, raw)
    run = api("lua_pcallk", index, ptr, index, index, index, c.c_ssize_t, ptr)
    read = api("lua_tolstring", ptr, ptr, index, c.POINTER(number))
    state = create()
    if not state:
        raise MemoryError("Lua 初始化失败")
    try:
        api("luaL_openlibs", None, ptr)(state)
        source = text.encode()
        failed = load(state, source, len(source), b"ocean", b"t") or run(state, 0, 1, 0, 0, None)
        size = number()
        value = read(state, -1, c.byref(size))
        if not value:
            raise ValueError("鱼群预演缺少输出")
        result = c.string_at(value, size.value)
        if failed:
            raise ValueError(result.decode("utf8", "replace"))
        return result
    finally:
        close(state)


def preview(scene, flock, dive, steps, lib):
    data = {n["id"]: n["components"]["azure.transform"]["data"]
            for n in scene["nodes"] if "azure.transform" in n["components"]}
    lines = []
    for k, component in data.items():
        vec = np.array(component["translation"], dtype=float)
        if not re.fullmatch("[a-z0-9-]+", k) or vec.shape != (3,) or not np.isfinite(vec).all():
            raise ValueError(f"无效的关卡节点 {k}")
        lines.append('nodes["'+k+'"]=node({'+','.join(map(str, vec))+'})')
    ids = sorted(i for i in data if i.startswith("fusilier-"))
    if ids != [f"fusilier-{i:02d}" for i in range(1, 19)]:
        raise ValueError("鱼群实例不完整")
    code = """
local nodes, log = {}, {}
local function node(p)
    return {
        translation=p, find=function(_,id) return nodes[id] end,
        get=function(this,_,field) return this[field] end,
        set=function(this,_,field,v) this[field]=v end,
    }
end
"""+"\n".join(lines)+"""
local function actor(id)
    local e = {self=nodes[id],assert=assert,math=math,table=table,string=string}
    return e
end
local camera=actor('camera')
local school=actor('station')
do
    local _ENV = camera
"""+dive+"""
end
do
    local _ENV = school
"""+flock+"""
end
camera.init()
school.init()
local function sample(n)
    local p,r=n.translation,n.rotation
    log[#log+1]=string.pack('<ffffff',p[1],p[2],p[3],r[1],r[2],r[3])
end
local maximum=0
local calls=0
local function budget()
    calls=calls+100
end
for step=0,"""+str(steps)+""" do
    if step>0 then
        camera.update(1/60)
        calls=0
        debug.sethook(budget,'',100)
        school.update(1/60)
        debug.sethook()
        maximum=math.max(maximum,calls)
    end
    sample(nodes.camera)
    for i=1,"""+str(len(ids))+""" do sample(nodes[string.format('fusilier-%02d',i)]) end
end
return string.pack('<I4',maximum)..table.concat(log)
"""
    blob = lua_eval(lib, code)
    return int.from_bytes(blob[:4], "little"), np.frombuffer(blob[4:], dtype="<f4").reshape(steps+1, len(ids)+1, 6)


def measures(scene, seq):
    camera, fish = seq[:, :1, :3], seq[:, 1:, :]
    pos = fish[:, :, :3]
    yaw, pitch = np.deg2rad(fish[:, :, 4:]).transpose(2, 0, 1)
    forward = np.stack([np.cos(yaw)*np.cos(pitch), -np.sin(pitch), -np.sin(yaw)*np.cos(pitch)], axis=2)
    motion = np.diff(pos, axis=0)
    speed = np.linalg.norm(motion, axis=2)
    alignment = np.sum(forward[1:]*motion, axis=2)/np.maximum(1.e-8, speed)
    turn = np.linalg.norm(np.diff(forward, axis=0), axis=2)
    scale = {n["id"]: n["components"]["azure.transform"]["data"]["scale"][0]
             for n in scene["nodes"] if n["id"].startswith("fusilier-")}
    size = np.array([scale[k] for k in sorted(scale)])
    a, b = np.triu_indices(len(size), 1)
    delta = pos[:, a]-pos[:, b]
    distance = np.linalg.norm(delta, axis=2)
    # 在局部包围盒的分离轴上求间隙。范围覆盖鱼尾和双侧胸鳍的完整摆幅。
    right = np.stack([np.sin(yaw), np.zeros_like(yaw), np.cos(yaw)], axis=2)
    axes = np.stack([forward, np.cross(right, forward), right], axis=-1)
    centres = pos - .033*size[None, :, None]*forward
    half = size[:, None]*np.array([.216, .101, .086])
    t, i = np.where(distance < .65)
    if not len(t):
        raise ValueError("缺少相邻鱼体，无法检查避让")
    first, second = a[i], b[i]
    left, right = axes[t, first], axes[t, second]
    diff = centres[t, first] - centres[t, second]
    cross = np.cross(left.transpose(0, 2, 1)[:, :, None], right.transpose(0, 2, 1)[:, None, :])
    cross = cross.reshape(len(t), 9, 3)
    cross /= np.maximum(1.e-7, np.linalg.norm(cross, axis=-1, keepdims=True))
    directions = np.concatenate([left.transpose(0, 2, 1), right.transpose(0, 2, 1), cross], axis=1)

    def radius(basis, extent):
        return np.sum(abs(directions @ basis)*extent[:, None], axis=2)

    separation = abs(np.einsum("ijk,ik->ij", directions, diff))
    margin = np.max(separation - radius(left, half[first]) - radius(right, half[second]), axis=1)
    return dict(minSpeed=float(speed.min()*60), maxSpeed=float(speed.max()*60),
                nearest=float(distance.min()), minMargin=float(margin.min()), minHeading=float(alignment.min()),
                minCamera=float(np.linalg.norm(pos-camera, axis=2).min()),
                minHeight=float(pos[:, :, 1].min()), maxHeight=float(pos[:, :, 1].max()),
                maxTurnDegrees=float(np.rad2deg(2.*np.arcsin(.5*turn.max()))))


def habitat_clearance(scene, seq):
    """在水平网格上保守估计鱼群与海底的净空，计入海草全部姿态。"""
    from test_station import decode
    from test_reef_animation import animated
    scale = {n["id"]: n["components"]["azure.transform"]["data"]["scale"][0]
             for n in scene["nodes"] if n["id"].startswith("fusilier-")}
    pos = seq[:, 1:, :3]
    # 整个摆尾周期都在此半径内。包含包围盒中心相对节点原点的偏移。
    radius = .287*max(scale.values())
    pitch = .05
    low = np.floor((pos.min(axis=(0, 1))[[0, 2]]-radius)/pitch).astype(int)
    high = np.ceil((pos.max(axis=(0, 1))[[0, 2]]+radius)/pitch).astype(int)
    roof = np.full(high-low+1, -np.inf)

    def contribute(bounds):
        # 三角形或整片摆动的叶面都占据其投影包围盒，遇到边缘向上取整。
        minimum, maximum = bounds
        lo = np.maximum(np.floor(minimum[:, [0, 2]]/pitch).astype(int)-low, 0)
        hi = np.minimum(np.floor(maximum[:, [0, 2]]/pitch).astype(int)-low, high-low)
        mask = (hi >= lo).all(axis=1) & (maximum[:, 1] >= pos[:, :, 1].min()-2.)
        for a, b, h in zip(lo[mask], hi[mask], maximum[mask, 1]):
            patch = roof[a[0]:b[0]+1, a[1]:b[1]+1]
            np.maximum(patch, h, out=patch)

    _, parts = decode("station")
    for values, indices in parts.values():
        triangles = values["POSITION"][indices]
        contribute((triangles.min(axis=1), triangles.max(axis=1)))
    grass, parts = decode("meadow")
    (values, indices), = parts.values()
    _, frames = animated(grass, values)
    contribute((frames.min(axis=0)[indices].min(axis=1), frames.max(axis=0)[indices].max(axis=1)))
    # 每个候选格按与鱼心的最小水平距离，求球面在该格能达到的最低高度。
    limit = int(np.ceil(radius/pitch))
    fish = pos.reshape(-1, 3)
    coords = fish[:, [0, 2]]/pitch-low
    centre = np.floor(coords).astype(int)
    margin = np.inf
    for x in range(-limit, limit+1):
        for z in range(-limit, limit+1):
            cells = centre+[x, z]
            delta = np.maximum(0., np.abs(cells+.5-coords)-.5)*pitch
            d = radius**2 - np.sum(delta**2, axis=1)
            near = d >= 0.
            if near.any():
                margin = min(margin, (fish[near, 1]-np.sqrt(d[near])-roof[tuple(cells[near].T)]).min())
    if not np.isfinite(margin) or margin <= 0.:
        raise ValueError(f"无法证明鱼群避开礁区，垂直余量 {margin:.4f} 米")
    return float(margin)


def check(scene, flock, dive, lib):
    peak, seq = preview(scene, flock, dive, 7199, lib)
    again, second = preview(scene, flock, dive, 1475, lib)
    np.testing.assert_array_equal(seq[:1476], second)
    metrics = measures(scene, seq)
    metrics["habitatMargin"] = habitat_clearance(scene, seq)
    metrics["nearestOnFilm"] = float(np.linalg.norm(second[36:, 1:, :3]-second[36:, :1, :3], axis=2).min())
    if not (np.isfinite(seq).all() and 0 < max(peak, again) < 100000
            and .35 < metrics["minSpeed"] <= metrics["maxSpeed"] < 1.8
            and metrics["minMargin"] > 0 and metrics["minCamera"] > 1. and metrics["nearestOnFilm"] > 2.
            and metrics["minHeading"] > .999 and metrics["maxTurnDegrees"] < 6.
            and -9.4 < metrics["minHeight"] < metrics["maxHeight"] < -4.2):
        raise ValueError(f"鱼群越界、重叠或朝向不连续，指令峰值 {peak}，运动范围 {metrics}")
    if not (seq[876, 1:, 0].mean() < -2. and seq[1180, 1:, 0].mean() > 1.):
        raise ValueError("鱼群没有经过主镜头")
    # 扰动邻鱼与相机，复核实际脚本的群体响应和预测避让。
    changed = json.loads(json.dumps(scene))
    for node in changed["nodes"]:
        if node["id"] == "fusilier-01":
            node["components"]["azure.transform"]["data"]["translation"][2] += .18
    _, perturbed = preview(changed, flock, dive, 24, lib)
    if np.max(np.abs(perturbed[-1, 2:, :3]-seq[24, 2:, :3])) < .001:
        raise ValueError("单条鱼偏移后邻鱼没有响应")
    p = seq[0, 1, :3]+[.36, 0., 0.]
    fixed = 'function init() self:set("azure.transform","translation", {' + ','.join(map(str,p)) + \
            '}) self:set("azure.transform","rotation",{0,0,0}) end function update(dt) end'
    _, close = preview(scene, flock, fixed, 24, lib)
    if np.linalg.norm(close[-1, 1, :3]-p) <= np.linalg.norm(seq[24, 1, :3]-p):
        raise ValueError("贴近后相机避让失效")
    return dict(metrics, frames=len(seq), replayed=len(second), maxInstructions=max(peak, again))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lua", type=Path, help="当前 Player 目录下的 Lua 5.4 动态库")
    args = parser.parse_args()
    result = check(json.loads((ASSETS/"underwater.azurelevel").read_bytes()),
                   (ASSETS/"school.lua").read_text(encoding="utf8"),
                   (ASSETS/"dive.lua").read_text(encoding="utf8"), args.lua)
    print(json.dumps(result, allow_nan=False, indent=2))

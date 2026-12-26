"""观测站的独立近景机位。沿用发布关卡的海面、照明、浮力和鱼群。"""
from dataclasses import dataclass, replace
from math import asin, atan2, cos, degrees, dist, isclose, radians, sin

from observatory_film import DIVE, LEVEL, check_clocks, require

DIVE_CHAPTERS = ((0, "靠近浮标"), (228, "穿过浪面"), (330, "沿链下潜"), (660, "珊瑚礁"),
                 (1002, "黄尾鱼群"), (1200, "仰望浮标"), (1320, "斯涅尔窗"))


@dataclass(frozen=True)
class View:
    name: str
    title: str
    note: str
    eye: tuple
    target: tuple
    fov: float
    frame: int

    @property
    def forward(self):
        length = dist(self.eye, self.target)
        return tuple((b-a)/length for a, b in zip(self.eye, self.target))

    def configure(self, scene):
        """只替换相机运动和初始位姿。旋转采用关卡的 XYZ 欧拉角，保持画面水平。"""
        x, y, z = self.forward
        pitch, yaw = atan2(-y, -z), asin(-x)
        roll = atan2(-sin(pitch)*sin(yaw), cos(pitch))
        node = next(n for n in scene["nodes"] if n["id"] == "camera")
        camera = node["components"]
        camera.pop("azure.script")
        camera["azure.transform"]["data"].update(
            translation=list(self.eye), rotation=[degrees(t) for t in (pitch, yaw, roll)])
        camera["azure.camera"]["data"]["fieldOfView"] = self.fov

    def verify(self, report, *, count=None):
        if count is None:
            count = self.frame + 3
        require(count > self.frame, "近景回放未到达指定模拟帧")
        rows = report["routeFrames"]
        require(report["scene"] == "ocean-observatory" and report["activeScripts"] == 1
                and len(rows) == count and report["fixedSteps"] == count-1
                and not report["scriptErrors"] and not report["presentationErrors"], "近景回放异常")
        scaling = report["sceneUpscaling"]
        require(scaling["path"] == "native" and not scaling["enabled"] and scaling["scalePercent"] == 100
                and (scaling["renderWidth"], scaling["renderHeight"]) == (1920, 1080), "近景需要原生 1080p")
        check_clocks(rows, 60)
        for i, row in enumerate(rows, 1):
            forward = [b-a for a, b in zip(row["camera"], row["target"])]
            require(row["frame"] == i and not row["loading"] and not row["loadError"]
                    and row["levelReference"] == LEVEL and row["levelRevision"] == rows[0]["levelRevision"]
                    and not row["scriptErrors"] and not row["presentationErrors"]
                    and dist(row["camera"], self.eye) < .0001 and dist(forward, self.forward) < .0001
                    and isclose(row["viewFovRadians"], radians(self.fov), abs_tol=.0001),
                    f"{self.name} 第 {i} 帧相机位置、方向或视野有误")


def sequence(view):
    """从模拟起点回放，保留近景帧前后共六秒。起点附近的机位从零开始。"""
    start = max(0, view.frame - 3*DIVE.fps)
    shot = replace(DIVE, name=view.name, warmup=start, frames=6*DIVE.fps)
    last = start+shot.frames-1
    keys = sorted({*range(start, last, shot.fps), view.frame, last})
    return shot, keys


WATER_VIEWS = (
    View("mooring", "锚链回摆", "固定机位侧看锚链。浮标随波浪升降，靠近锚座的链环转动，中段稍后回摆。",
         (-4.65, -6.72, 5.95), (.8, -5.75, .76), 80, 229),
    View("links", "锚座与链环", "近看锚座上方的链环。对照仪器和标尺，观察链条在绷紧和松弛时的角度。",
         (.53, -9.55, 3.08), (.83, -9.7, .75), 52, 202),
    View("window", "斯涅尔窗", "从水下仰望天空。窗内可见云层与浮标，窗外是水面的全反射。观察沿窗缘掠过的波纹。",
         (.2, -8.8, 2.65), (.2, .01, 2.19), 113, 240),
)
REEF_VIEWS = (
    View("garden", "盘珊瑚与管海绵", "背光的薄缘勾出盘珊瑚的层次。右侧岩面上有脑纹珊瑚和成簇的管海绵。",
         (1.16, -9.63, 3.23), (3.28, -10.07, 1.85), 61, 9),
    View("rock", "玄武岩与海扇", "沿玄武岩的裂隙看过去，长叶、海扇和枝状珊瑚分别占据了不同高度。",
         (-1.84, -9.76, 1.31), (-3.33, -10.10, .06), 62, 12),
    View("shell", "海星与碎石", "海星贴着起伏的沙面展开。沿光带看向沟底，可以看到细沙掩埋了部分碎石。",
         (-.11, -10.30, 2.53), (-.61, -11.17, 1.61), 56, 24),
    View("gully", "沙脊上的光纹", "聚光带横过沙沟。底座周围的阴影、沙纹和细砾仍然可见。",
         (.60, -9.75, 3.20), (.12, -11.17, 1.65), 60, 60),
    View("camera", "水下相机", "观察窗、保护框、换能器和电缆固定在同一支架上。左侧是独立的锚链。",
         (1.58, -9.56, 1.58), (1.312, -9.80, -.324), 55, 9),
    View("shoal", "黄尾鱼群", "从沙沟上方看鱼群游过锚链。放大可见鱼身的蓝色侧线和分叉的尾鳍。",
         (.42, -8., 3.47), (-.1, -8.24, 1.97), 52, 1066),
)
VIEWS = WATER_VIEWS + REEF_VIEWS


def gallery_views(folder):
    """保留礁区六个机位。水体机位可独立加入，每段短片都须有同机位照片。"""
    selected = []
    for view in WATER_VIEWS:
        if (folder / view.name).is_dir():
            selected.append(view)
        else:
            require(not (folder / (view.name + "-motion")).exists(), f"{view.name} 缺少参考照片")
    return (*selected, *REEF_VIEWS)

"""采集海天分镜、潮汐岬运镜和礁石绕流的连续固定镜头。"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, replace
from hashlib import sha256
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from artifact_budget import check

ENGINE = Path(__file__).resolve().parents[1]
FPS = 30
DISSOLVE = 18
TOTAL = 1440


@dataclass(frozen=True)
class Shot:
    name: str
    project: str
    first: int
    frames: int
    warmup: int
    pose: tuple[float, ...] = ()
    end_pose: tuple[float, ...] = ()
    fps: int = FPS

    def record(self) -> dict:
        return dict(vars(self), pose=list(self.pose), end_pose=list(self.end_pose))


SHOTS = (
    Shot("dawn", "OceanClouds", 0, 249, 25,
         (-1260, 3.38, 72, -1257.3867884183087, .752394118358088, 47.13695261579316, 40)),
    Shot("beams", "OceanClouds", 231, 288, 10,
         (-2880, 5, 1440, -2874.15, 2, 1420.87, 54)),
    Shot("buoy", "OceanCloudsMesh", 501, 258, 10, (3.9, 2.6, 7.6, -1.7, .78, 0, 52)),
    Shot("coast", "OceanCoast", 741, 378, 38),
    Shot("sunset", "OceanClouds", 1101, 339, 10, (0, 4.3, 18, -10, 4.84, .68, 28)),
)
OFFSHORE = (*SHOTS[:3], replace(SHOTS[-1], first=SHOTS[3].first))

# Each moving camera retains 24 frames of preroll and ends its shot while
# still in motion. Coordinates are eye XYZ, target XYZ and vertical FOV.
TOUR = (
    Shot("wide", "OceanCoast", 0, 330, 24,
         (-6.7, 5.05, 10.4, .2, 2.24, 1., 56), (-5.25, 4.25, 8.5, .75, 2.03, -.2), fps=60),
    Shot("rock", "OceanCoast", 330, 390, 24,
         (-6.54, 2.22, 3.74, -4.25, .43, -1.4, 48), (-4.38, 1.78, 3.60, -3.87, .45, -1.63), fps=60),
    Shot("foam", "OceanCoast", 720, 330, 24,
         (1.8, 2.58, 5.66, 2.44, .02, 1.38, 48), (3., 2., 4.69, 3.43, .14, .51), fps=60),
    Shot("tide", "OceanCoast", 1050, 330, 24,
         (-.03, 1.82, 3.91, -.91, 1.03, -3.16, 56), (-1.13, 1.31, 3.25, -1.75, .93, -4.52), fps=60),
)

# Two independent, uncut views of the same incoming wave. Keep the
# retreat in frame, including the interval before the next front arrives.
CYCLES = (
    Shot("reef", "OceanCoast", 0, 540, 36, (1.4, 1.7, 1.1, 4.2, .14, -2.5, 47), fps=60),
    Shot("channels", "OceanCoast", 0, 540, 36, (3.1, 5.4, .4, 4.1, .01, -2.42, 43), fps=60),
)
COAST_CYCLE = (*TOUR, replace(CYCLES[0], first=sum(s.frames for s in TOUR)))
CONTROL = replace(CYCLES[0], name="no-reef")
COAST_LEVEL = "assets/coast.azurelevel"


def reserve(run: Path, mib: int) -> None:
    admission = check(ENGINE / "build", run=run, planned=mib * 2**20)
    if not admission["allowed"]:
        raise RuntimeError(admission["reasons"])


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        result = sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def project_inputs(project: Path) -> dict[str, str]:
    files = [project / "project.azureproject", *sorted((project / "assets").rglob("*"))]
    return {p.relative_to(project).as_posix(): digest(p) for p in files if p.is_file()}


def check_inputs(root: Path) -> None:
    frozen = json.loads((root / "inputs.json").read_bytes())["project"]
    actual = project_inputs(root / "project")
    changed = sorted(k for k in actual.keys() | frozen.keys() if actual.get(k) != frozen.get(k))
    if changed:
        raise ValueError(f"拍摄工程输入已变化 {changed}")


def solar_parameters(shot: Shot) -> dict:
    # Sun elevation falls from +1.65 to -6.10 degrees, including both ends.
    delta = 7.75 / (shot.frames - 1)
    return dict(periodSeconds=360 / (FPS * delta), startHour=18 - (1.65 + (shot.warmup + 1) * delta) / 15,
                eastAzimuth=145, noonElevation=90)


def apply_weather(shot: Shot, level: dict, solar_script: Path) -> None:
    nodes = {node["id"]: node["components"] for node in level["nodes"]}
    sky = nodes["sky"]
    sun = sky["azure.atmosphere"]["data"]
    clouds = nodes["clouds"]["azure.volumetric-cloud"]["data"]
    if shot.name == "dawn":
        sun.update(sunDirection=[-.09045373750380348, .06279051952931337, -.9939192482434536],
                   sunDiskRadiusDegrees=.60)
        clouds.update(coverage=.17, shapeScale=.85, baseAltitudeMeters=1300,
                      densityMultiplier=.34, extinctionPerMeter=.00135)
    elif shot.name == "beams":
        sun.update(sunDirection=[.28, .28, -.91826])
        clouds.update(coverage=.635, shapeScale=.38, layerThicknessMeters=1340,
                      extinctionPerMeter=.011, shadowSpanMeters=10240., windDirectionDegrees=32)
    elif shot.name == "sunset":
        sun.update(sunDirection=[-.5733386133172135, .028793952368263466, -.8188123977972664],
                   sunDiskRadiusDegrees=.64, driveDirectionalLight=True)
        clouds.update(coverage=.17, shapeScale=.85, baseAltitudeMeters=1300,
                      densityMultiplier=.33, extinctionPerMeter=.00115)
        for kind, version, data in (("azure.sun-orientation", 1, {"enabled": True}),
                                    ("azure.transform", 1, {"rotation": [0, 0, 0]}),
                                    ("azure.script", 2, {"asset": "assets:/solar-cycle.lua"})):
            sky[kind] = dict(type=kind, version=version, data=data)
        script = solar_script.read_text(encoding="utf8")
        for key, value in solar_parameters(shot).items():
            script, count = re.subn(rf"^local {key} = .*", f"local {key} = {value}", script, flags=re.M)
            if count != 1:
                raise ValueError(f"太阳脚本参数缺失或重复 {key}")
        solar_script.write_text(script, encoding="utf8")


def camera_script(shot: Shot) -> str:
    def vector(values):
        return "{" + ", ".join(map(str, values)) + "}"

    if not shot.end_pose:
        raise ValueError("需要运镜的起点和终点")
    return f"""local beginEye = {vector(shot.pose[:3])}
local endEye = {vector(shot.end_pose[:3])}
local beginAim = {vector(shot.pose[3:6])}
local endAim = {vector(shot.end_pose[3:])}
local time = 0
local function publish()
    local t = math.min(1, math.max(0, time / {(shot.frames + 2 * shot.warmup) / shot.fps}))
    local a = t * (.52 + .48*t*(3 - 2*t))
    local b = 1-a
    local p, d = {{}}, {{}}
    for i=1,3 do
        p[i] = beginEye[i]*b + endEye[i]*a
        d[i] = beginAim[i]*b + endAim[i]*a - p[i]
    end
    local mag = math.sqrt(d[1]^2 + d[2]^2 + d[3]^2)
    local pitch = math.atan(-d[2], -d[3])
    local yaw = math.asin(-d[1]/mag)
    local roll = math.atan(-math.sin(pitch)*math.sin(yaw), math.cos(pitch))
    self:set("azure.transform", "translation", p)
    self:set("azure.transform", "rotation", {{math.deg(pitch), math.deg(yaw), math.deg(roll)}})
end
function init() publish() end
function update(dt)
    time = time + dt
    publish()
end
"""


def prepare_tour(shot: Shot, project: Path) -> None:
    path = project / "assets/coast.azurelevel"
    level = json.loads(path.read_bytes())
    view = next(n["components"] for n in level["nodes"] if n["id"] == "camera")
    view["azure.camera"]["data"].update(fieldOfView=shot.pose[6], farPlane=5000)
    view["azure.transform"]["data"]["translation"] = shot.pose[:3]
    view["azure.script"] = dict(type="azure.script", version=2, data=dict(asset="assets:/drift.lua"))
    path.write_text(json.dumps(level, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    (path.parent / "drift.lua").write_text(camera_script(shot), encoding="utf8")
    metadata = dict(dependencies=[], id="fc561d0a-c554-4769-9263-64da8f3be95b", schemaVersion=1, settings={})
    (path.parent / "drift.lua.azmeta").write_text(json.dumps(metadata), encoding="utf8")
    focus = dict(schemaVersion=1, actions=[dict(frame=0, action="focus", focused=True)])
    (project / "focus.json").write_text(json.dumps(focus), encoding="utf8")


def prepare(shot: Shot, project: Path, coast: Path | None) -> Path:
    if shot.project == "OceanCoast" and coast is None:
        project.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([sys.executable, "-B", str(ENGINE / "projects/OceanCoast/generate.py"),
                        "--weathered-rocks", "--stage", str(project)], check=True)
    else:
        source = coast if shot.project == "OceanCoast" else ENGINE / "projects" / shot.project
        if shot.project == "OceanCoast" and not (source / "assets/shore.gltf").is_file():
            raise FileNotFoundError("请先生成潮汐岬底床并使用 --coast 指定工程目录")
        project.mkdir(parents=True)
        shutil.copyfile(source / "project.azureproject", project / "project.azureproject")
        shutil.copytree(source / "assets", project / "assets")
    if shot == CONTROL:
        check_cycle_input(project)
        (project / COAST_LEVEL).write_text(json.dumps(cycle_scene(False), ensure_ascii=False, indent=2) + "\n",
                                             encoding="utf8")
    if shot.end_pose:
        prepare_tour(shot, project)
    if shot.project == "OceanClouds":
        path = project / "assets/ocean.azurelevel"
        data = json.loads(path.read_bytes())
        apply_weather(shot, data, project / "assets/solar-cycle.lua")
        path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    return project / "project.azureproject"


def arguments(shot: Shot, project: Path, root: Path) -> list[str]:
    args = ["--project", str(project), "--headless", "--width", "1920", "--height", "1080",
            "--qa-camera", "scene", "--fixed-frame-step", "--capture-fps", str(shot.fps),
            "--runtime-report", str(root / "runtime.json"),
            "--save-root", str(root / "save"), "--capture-dir", str(root / "frames"),
            "--capture-frames", str(shot.frames + shot.warmup)]
    if shot.end_pose:
        args.extend(["--game-actions", str(project.parent / "focus.json")])
    elif shot.pose:
        args.extend(["--qa-camera-pose", *map(str, shot.pose)])
    return args


def check_runtime(shot: Shot, report: dict) -> None:
    if report["scriptErrors"]:
        raise ValueError(f"脚本运行失败 {shot.name}")
    if shot.name == "sunset" or shot.end_pose:
        if not report["activeScripts"]:
            raise ValueError(f"缺少太阳或相机脚本 {shot.name}")
    if shot.end_pose:
        frames = report["routeFrames"]
        if len(frames) != shot.warmup + shot.frames or any(row["frame"] != i for i, row in enumerate(frames, 1)):
            raise ValueError(f"相机记录不完整 {shot.name}")
        if len({tuple(row["camera"]) for row in frames}) <= .88 * len(frames):
            raise ValueError(f"相机未按轨迹移动 {shot.name}")


def check_capture(shot: Shot, manifest: dict) -> None:
    count = shot.frames + shot.warmup
    expected = dict(width=1920, height=1080, sceneRenderWidth=1920, sceneRenderHeight=1080,
                    fps=shot.fps, capturedFrames=count, renderedFrames=count, diagnosticView="beauty",
                    qaIsolation="beauty", qaCamera="scene", hudEnabled=False)
    mismatches = [key for key, value in expected.items() if manifest.get(key) != value]
    if mismatches:
        raise ValueError(f"实拍参数不符 {shot.name} {mismatches}")
    if not shot.pose:
        return  # The fixed shore camera comes from the selected project.
    if not math.isclose(manifest["cameraLens"]["verticalFovRadians"], math.radians(shot.pose[6]), abs_tol=.001):
        raise ValueError(f"实拍视场不符 {shot.name}")
    if not shot.end_pose:
        # The manifest stores world positions with six significant digits.
        actual = manifest["qaCameraPosition"] + manifest["qaCameraTarget"]
        if len(actual) != 6 or any(not math.isclose(x, y, abs_tol=.01) for x, y in zip(actual, shot.pose)):
            raise ValueError(f"实拍机位不符 {shot.name}")


def capture(shot: Shot, options, *, streaming: bool = False) -> None:
    reserve(options.run, 640 if streaming else 100 + (shot.frames + shot.warmup) * 9)
    root = options.run / "showcase" / shot.name
    if streaming and root.exists():
        raise ValueError(f"流式拍摄需要新目录 {root}")
    project = prepare(shot, root / "project", options.coast)
    if shot in CYCLES or shot == CONTROL:
        check_cycle_input(project.parent, enabled=shot != CONTROL)
    command = [str(options.player), *arguments(shot, project, root)]
    if options.resources:
        command.extend(["--resource-root", str(options.resources)])
    elif streaming:
        command.extend(["--resource-root", str(root)])
    inputs = dict(player=digest(options.player), project=project_inputs(project.parent))
    if streaming:
        from stream_capture import PRODUCER_RATE, pipe_command, record, write
        command.extend(["--set", f"runtime.maxFrameRate={PRODUCER_RATE}"])
        shaders = (options.resources or options.player.parent) / "shaders"
        if not (shaders / "ocean_surface.frag.spv").is_file():
            raise ValueError("流式采集需要完整的海面着色器")
        inputs["shaders"] = {p.name: digest(p) for p in sorted(shaders.glob("*.spv"))}
    (root / "inputs.json").write_text(json.dumps(inputs, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    (root / "command.json").write_text(json.dumps(command, ensure_ascii=False), encoding="utf8")
    if streaming:
        output = root / "clip.mp4"
        pipe = pipe_command(ffmpeg(), output, shot.fps, encode_options(shot))
        write(root / "encoding.json", dict(command=pipe, png="store", writers=4))
        keys = record(root, shot, command, pipe, (shot.warmup, shot.warmup + shot.frames // 2))
    else:
        env = os.environ.copy()
        env.setdefault("AZURERENDER_CAPTURE_WRITERS", "4")
        env["PATH"] = str(options.player.parent) + os.pathsep + env["PATH"]
        with (root / "player.log").open("wb") as stream:
            subprocess.run(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT, check=True)
    log = (root / "player.log").read_text(encoding="utf8", errors="replace")
    if "Allocator after unload: buffers=0 images=0" not in log or re.search(r"VUID-|SYNC-HAZARD|Validation Error", log):
        raise RuntimeError(f"资源或同步检查失败 {root}")
    check_inputs(root)
    check_capture(shot, json.loads((root / "frames/capture_manifest.json").read_bytes()))
    check_runtime(shot, json.loads((root / "runtime.json").read_bytes()))
    if streaming:
        if ("PNG sequence compression: store" not in log or digest(options.player) != inputs["player"]
                or {p.name: digest(p) for p in sorted(shaders.glob("*.spv"))} != inputs["shaders"]):
            raise ValueError("拍摄程序、着色器或 PNG 写入格式不符")
        report = verify_movie(output, (replace(shot, first=0),))
        report.update(keys=keys, pictures=digest(root / "png-sha256.json"), inputs=digest(root / "inputs.json"))
        write(root / "clip.json", report)
        print(output, report["frames"], report["sha256"])


def cycle_scene(enabled: bool) -> dict:
    scene = json.loads((ENGINE / "projects/OceanCoast" / COAST_LEVEL).read_bytes())
    obstacles = [node.get("components", {}).get("azure.shore-obstacle", {}).get("data", {})
                 for node in scene["nodes"] if node.get("visible", True)]
    active = [obj for obj in obstacles if obj.get("enabled") is True]
    if not active:
        raise ValueError("潮汐岬关卡未启用浅水阻流")
    for obj in active:
        obj["enabled"] = enabled
    return scene


def check_cycle_input(project: Path, *, enabled=True) -> None:
    if json.loads((project / COAST_LEVEL).read_bytes()) != cycle_scene(enabled):
        raise ValueError("礁石镜头的关卡或阻流开关与拍摄计划不符")


def ffmpeg() -> str:
    executable = shutil.which("ffmpeg")
    if not executable:
        import imageio_ffmpeg
        executable = imageio_ffmpeg.get_ffmpeg_exe()
    return executable


def check_sequence(shot: Shot, source: Path) -> None:
    names = {f"frame_{i:06d}.png" for i in range(shot.warmup + shot.frames)}
    if names != {p.name for p in source.glob("frame_*.png") if p.is_file() and p.stat().st_size}:
        raise ValueError(f"帧序列缺失、为空或含额外帧 {source}")


def encode_options(shot: Shot, *, bt709: bool = False) -> list[str]:
    options = ["-frames:v", str(shot.frames), "-an", "-c:v", "libx264", "-threads", "6",
               "-preset", "veryfast", "-movflags", "+faststart"]
    if bt709 or shot.end_pose or shot in CYCLES:
        return options + ["-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                          "-crf", "14", "-g", str(2 * shot.fps), "-colorspace", "bt709",
                          "-color_primaries", "bt709", "-color_trc", "bt709"]
    return options + ["-crf", "12", "-pix_fmt", "yuv444p"]


def encode(shot: Shot, run: Path) -> None:
    reserve(run, 350)
    root = run / "showcase" / shot.name
    source = root / "frames"
    check_inputs(root)
    check_capture(shot, json.loads((source / "capture_manifest.json").read_bytes()))
    check_runtime(shot, json.loads((root / "runtime.json").read_bytes()))
    check_sequence(shot, source)
    if shot in CYCLES:
        check_cycle_input(root / "project")
    output = root.parent / (shot.name + ".mp4") if shot in CYCLES else root / "clip.mp4"
    subprocess.run([ffmpeg(), "-n", "-v", "error", "-xerror", "-framerate", str(shot.fps),
                    "-start_number", str(shot.warmup), "-i", str(source / "frame_%06d.png"),
                    *encode_options(shot), str(output)], check=True)
    if shot in CYCLES:
        report = verify_movie(output, (shot,))
        report["inputs"] = json.loads((root / "inputs.json").read_bytes())
        output.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


def edit_graph(shots=SHOTS) -> str:
    total = shots[-1].first + shots[-1].frames
    steps = [f"[{i}:v]format=yuv444p,fps={FPS}[f{i}]" for i in range(len(shots))]
    prev = "f0"
    for i, shot in enumerate(shots[1:], 1):
        steps.append(f"[{prev}][f{i}]xfade=transition=fade:duration={DISSOLVE/FPS:.3f}:"
                     f"offset={shot.first/FPS:.9f}[x{i}]")
        prev = f"x{i}"
    steps.append(f"[{prev}]fade=t=in:s=0:n=13,fade=t=out:s={total-19}:n=18,"
                 f"trim=end_frame={total},format=yuv420p[v]")
    return ";".join(steps)


def verify_movie(movie: Path, shots) -> dict:
    total = shots[-1].first + shots[-1].frames
    rate = shots[0].fps
    result = subprocess.run([ffmpeg(), "-v", "error", "-xerror", "-i", str(movie), "-vf", "scale=240:135",
                             "-fps_mode", "passthrough", "-f", "framemd5", "-"],
                            stdout=subprocess.PIPE, text=True, check=True)
    rows = [row.split(",") for row in result.stdout.splitlines() if row and not row.startswith("#")]
    if (f"#tb 0: 1/{rate}\n" not in result.stdout or len(rows) != total
            or any(int(row[2]) != i for i, row in enumerate(rows))):
        raise ValueError("成片帧数、帧率或时间戳异常")
    # The two fades in the sky films can both reach black.
    if (shots[0].end_pose or len(shots) == 1) and len({row[-1].strip() for row in rows}) != total:
        raise ValueError("成片出现重复帧")
    return dict(frames=total, fps=rate, sha256=digest(movie), shots=[shot.record() for shot in shots])


def checked_report(movie: Path, shots) -> dict:
    meta = json.loads(movie.with_suffix(".json").read_bytes())
    total = shots[-1].first + shots[-1].frames
    if meta["frames"] != total or meta["fps"] != shots[0].fps or digest(movie) != meta["sha256"]:
        raise ValueError(f"影片与验片记录不匹配 {movie}")
    if meta["shots"] != [s.record() for s in shots]:
        raise ValueError(f"影片机位或时段与拍摄计划不符 {movie}")
    return meta


def coast_playlist(root: Path, shots) -> str:
    files = [f"{s.name}/clip.mp4" for s in TOUR]
    if shots == COAST_CYCLE:
        take = CYCLES[0]
        movie = root / (take.name + ".mp4")
        checked_report(movie, (take,))
        files.append(movie.name)
    return "ffconcat version 1.0\n" + "".join(f"file {name}\n" for name in files)


def assemble(run: Path, shots=SHOTS) -> None:
    reserve(run, 450)
    root = run / "showcase"
    name = {SHOTS: "ocean-sky", OFFSHORE: "fft-sky", TOUR: "ocean-coast", COAST_CYCLE: "coast-cycle"}[shots]
    movie = root / (name + ".mp4")
    exe = ffmpeg()
    if shots in (TOUR, COAST_CYCLE):
        playlist = root / ("coast.ffconcat" if shots == TOUR else "coast-cycle.ffconcat")
        playlist.write_text(coast_playlist(root, shots), encoding="ascii")
        args = ["-f", "concat", "-i", str(playlist), "-map", "0:v:0", "-c", "copy",
                "-video_track_timescale", "60000"]
    else:
        args = []
        for shot in shots:
            args.extend(["-threads", "2", "-i", str(root / shot.name / "clip.mp4")])
        args.extend(["-filter_complex_threads", "4", "-filter_complex", edit_graph(shots), "-map", "[v]",
                     "-an", "-c:v", "libx264", "-threads", "6", "-crf", "15", "-preset", "fast",
                     "-fps_mode", "passthrough"])
    subprocess.run([exe, "-n", "-v", "error", "-xerror", *args, "-movflags", "+faststart", str(movie)],
                   check=True)
    report = verify_movie(movie, shots)
    movie.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    print(movie)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", required=True, type=Path)
    parser.add_argument("--player", type=Path, default=ENGINE / "build/ninja-msvc-release/AzurePlayer.exe")
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--coast", type=Path, help="复用已有的潮汐岬工程目录，省略时生成风化礁石")
    group = parser.add_mutually_exclusive_group(required=True)
    sources = {shot.name: shot for shot in (*SHOTS, *TOUR, *CYCLES)}
    group.add_argument("--capture", choices=(*sources, CONTROL.name))
    group.add_argument("--stream", choices=[s.name for s in SHOTS], help="边拍边编码海天分镜，仅留关键原图")
    group.add_argument("--encode", choices=sources)
    group.add_argument("--assemble", action="store_true")
    group.add_argument("--assemble-sea", action="store_true")
    group.add_argument("--assemble-coast", action="store_true")
    group.add_argument("--assemble-coast-cycle", action="store_true", help="四段近岸运镜后接完整的低机位礁石长镜头")
    options = parser.parse_args()
    for key in ("run", "player", "resources", "coast"):
        if value := getattr(options, key):
            setattr(options, key, value.resolve(strict=True))
    if options.assemble:
        assemble(options.run)
    elif options.assemble_sea:
        assemble(options.run, OFFSHORE)
    elif options.assemble_coast:
        assemble(options.run, TOUR)
    elif options.assemble_coast_cycle:
        assemble(options.run, COAST_CYCLE)
    elif options.capture:
        capture(CONTROL if options.capture == CONTROL.name else sources[options.capture], options)
    elif options.stream:
        capture(sources[options.stream], options, streaming=True)
    else:
        encode(sources[options.encode], options.run)


if __name__ == "__main__":
    main()

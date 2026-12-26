"""把核验过的下潜影片、诊断图与标板整理成可离线使用的验片目录。"""
import argparse
from collections import Counter
import csv
import json
import math
from pathlib import Path
import shutil
from statistics import median

from PIL import Image, ImageDraw, ImageFont

from observatory_film import (DIVE, ENGINE, digest, match_route, project_inputs, read, require,
                              reserve, trajectory, write)
from observatory_views import DIVE_CHAPTERS, WATER_VIEWS, gallery_views, sequence


STILLS = ((36, "buoy", "海面与浮标"), (150, "foam", "吃水线与白沫"), (277, "line", "穿过浪面"),
          (528, "chain", "沿锚链下潜"), (876, "station", "礁间沙沟"), (1014, "light", "灯光与标尺"),
          (1086, "school", "黄尾鱼群"), (1164, "garden", "海扇与海草"), (1474, "surface", "斯涅尔窗"))
HABITAT = (("contact", 150), ("school", 1086), ("meadow", 1164))
CONTROL_FRAMES = (36, 150, 277, 528, 800, 876, 934, 1014, 1086, 1140, 1164, 1390, 1474)
GUIDES = (("boundary", 277), ("paths", 876), ("transmission", 876), ("shafts", 1014),
          ("particles", 876), ("flux", 876), ("interface", 1474))
LAMP = ("unlit", "surface", "clear", "shadow", "reference")
DETAIL = ("caustics", "snow", "silt", "lens")
AXIS = ("unlit", "surface", "snow", "shadow")


def inventory(coast):
    """模型内嵌图像归入模型，多个关卡引用同一资源按元数据标识计一次。"""
    projects, ids = [], set()
    for manifest in sorted((ENGINE / "projects").glob("*/project.azureproject")):
        root, config = manifest.parent, read(manifest)
        scenes, assets = [], []
        for path in sorted((root / "assets").rglob("*.azurelevel")):
            level = read(path)
            settings = level.get("renderSettings", {})
            features = settings.get("featureIds", [])
            if not {"environment.fft-ocean", "environment.volumetric-clouds"}.intersection(features):
                continue
            ref = "assets:/" + path.relative_to(root / "assets").as_posix()
            scenes.append(dict(path=ref, sceneId=level["id"], pipeline=settings.get("pipelineId"),
                               features=features, startup=ref == config["startupScene"],
                               nodes=[node["id"] for node in level["nodes"]],
                               resources=level.get("resources", [])))
        if not scenes:
            continue
        for meta in sorted((root / "assets").rglob("*.azmeta")):
            key = read(meta)["id"]
            require(key not in ids, f"资产标识重复 {key}")
            ids.add(key)
            path = meta.with_suffix("")
            src = path
            entry = dict(assetId=key, path=path.relative_to(ENGINE).as_posix(),
                         metadata=meta.relative_to(ENGINE).as_posix(), sourceFile=path.is_file())
            if root.name == "OceanCoast" and path.name == "shore.gltf":
                src = coast / "assets/shore.gltf"
                entry.update(generator="projects/OceanCoast/generate.py", options=["--weathered-rocks"])
            entry["sha256"] = digest(src)
            if src.suffix == ".gltf":
                data = read(src)
                primitives = [p for mesh in data["meshes"] for p in mesh["primitives"]]
                accessors = data["accessors"]
                entry["model"] = dict(
                    vertices=sum(accessors[p["attributes"]["POSITION"]]["count"] for p in primitives),
                    triangles=sum(accessors[p["indices"]]["count"] // 3 for p in primitives
                                  if "indices" in p and p.get("mode", 4) == 4),
                    materials=len(data.get("materials", [])), images=len(data.get("images", [])),
                    joints=sum(len(skin["joints"]) for skin in data.get("skins", [])),
                    clips=len(data.get("animations", [])),
                    normalMaps=sum("normalTexture" in mat for mat in data.get("materials", [])))
            assets.append(entry)
        projects.append(dict(project=root.name, title=config["name"], projectId=config["id"],
                             startup=config["startupScene"], sha256=digest(manifest), scenes=scenes, assets=assets))
    kinds = Counter(Path(a["path"]).suffix for p in projects for a in p["assets"])
    count = sum(len(p["scenes"]) for p in projects)
    require(len(projects) == 3 and count == 4 and kinds == {".azurelevel": 4, ".lua": 3, ".gltf": 6, ".json": 1},
            "工程和资产清单已变化，请复核验片说明")
    return dict(projectCount=len(projects), levelCount=count, logicalAssetCount=len(ids), byType=kinds,
                projects=projects)


def copy(source, target, size=(1920, 1080)):
    if source.suffix == ".png":
        with Image.open(source) as image:
            require(image.size == size and image.format == "PNG", f"原图尺寸错误 {source}")
            image.verify()
    shutil.copyfile(source, target)
    require(digest(source) == digest(target), f"复制文件发生变化 {target.name}")


def export_frames(folder, rows, samples):
    require(len(rows) == len(samples) == DIVE.frames, "逐帧数据长度不符")
    with (folder / "Film-frames.csv").open("w", newline="", encoding="utf-8-sig") as stream:
        table = csv.writer(stream)
        table.writerow(["正片帧", "模拟帧", "秒", "相机X", "相机Y", "相机Z", "目标X", "目标Y", "目标Z",
                        "垂直视场角（弧度）", "缩图平均亮度", "高亮占比", "与上帧平均绝对差"])
        for i, (row, values) in enumerate(zip(rows, samples)):
            table.writerow([i, i + DIVE.warmup, round(i / DIVE.fps, 8), *row["camera"], *row["target"],
                            row["viewFovRadians"], *values])


def make_stills(dest, movie):
    sheet = Image.new("RGB", (1920, 360 * ((len(STILLS) + 2) // 3)), "#071526")
    draw, font = ImageDraw.Draw(sheet, "RGBA"), ImageFont.load_default(size=22)
    stills = []
    for index, (number, key, label) in enumerate(STILLS):
        name = "still-" + key
        path = movie / "underwater/frames" / f"frame_{number:06d}.png"
        frame = number - DIVE.warmup
        stills.append(dict(name=name, label=label, frame=frame))
        with Image.open(path) as raw:
            rgb = raw.convert("RGB")
            rgb.resize((480, 270), Image.Resampling.LANCZOS).save(dest / (name + ".jpg"), quality=93)
            x, y = index % 3 * 640, index // 3 * 360
            sheet.paste(rgb.resize((640, 360), Image.Resampling.LANCZOS), (x, y))
            draw.rectangle((x+15, y+310, x+144, y+345), fill=(4, 15, 28, 204))
            draw.rectangle((x+15, y+310, x+18, y+345), fill="#ff9d73")
            draw.text((x+29, y+327), f"00:{frame//60:02d}:{frame%60:02d}", font=font, anchor="lm", fill="white")
            if number == 876:
                rgb.save(dest / "poster.jpg", quality=96, subsampling=0)
        copy(path, dest / (name + ".png"))
    sheet.save(dest / "Dive.jpg", quality=95, subsampling=0)
    return stills


def motion_file(folder, view):
    return folder / (view.name + "-motion") / (view.name + ".mp4")


def copy_motion(dest, folder, view, reference, still, report):
    """检查近景静帧与视频来自同一机位，并把复验过的短片加入图册。"""
    path = motion_file(folder, view)
    root = path.parent
    if not root.exists():
        return {}
    inputs = read(root / "inputs.json")
    proof = read(root / "verification.json")
    shot, keys = sequence(view)
    expected = [str(i-shot.warmup) for i in keys]
    require(all(reference[k] == inputs[k] for k in ("source", "project", "shaders", "player"))
            and proof["shot"] == shot.record() and proof["frames"] == shot.frames
            and proof["referenceFrame"] == view.frame and proof["reference"] == digest(still)
            and proof["pictures"] == digest(root / "png-sha256.json")
            and proof["runtime"] == digest(root / "runtime.json") and proof["sha256"] == digest(path)
            and set(proof["meanErrors"]) == set(expected)
            and all(0 <= v < 7 for v in proof["meanErrors"].values()), f"{view.name} 影片与近景记录不符")
    motion = read(root / "runtime.json")
    view.verify(motion, count=shot.warmup+shot.frames)
    rows = report["routeFrames"]
    match_route(rows, motion["routeFrames"][:len(rows)], view.name)
    filename = "reef-" + path.name
    copy(path, dest / filename)
    return dict(movie=filename, seconds=shot.frames//shot.fps, stillFrame=view.frame-shot.warmup)


def make_closeups(dest, folder, baseline, level):
    """每张近景都由单独的固定相机拍摄，核对工程差异、脚本时钟和原图摘要。"""
    if folder is None:
        return []
    pictures = []
    for view in gallery_views(folder):
        root = folder / view.name
        info = read(root / "inputs.json")
        require(all(info[k] == baseline[k] for k in ("source", "shaders", "player"))
                and info["frames"] == [view.frame] and info["width"] == 1920 and not info["coaxial"]
                and read(root / "validation.json")["passed"], f"{view.name} 输入或截图记录不符")
        expected = read(level)
        view.configure(expected)
        scene = "assets/underwater.azurelevel"
        path = root / "project" / scene
        require(read(path) == expected and
                info["project"] == {**baseline["project"], scene: digest(path)},
                f"{view.name} 除相机外的场景输入有变化")
        report = read(root / "runtime.json")
        view.verify(report)
        original = root / "captures" / f"view-{view.frame:04d}.png"
        require(read(root / "checksums.json") == {original.name: digest(original)}, f"{view.name} 原图变化")
        name = "reef-" + view.name
        copy(original, dest / (name + ".png"))
        with Image.open(original) as raw:
            raw.convert("RGB").resize((480, 270), Image.Resampling.LANCZOS).save(dest / (name + ".jpg"), quality=93)
        clip = copy_motion(dest, folder, view, info, original, report)
        pictures.append(dict(name=name, label=view.title, note=view.note, frame=view.frame,
                             eye=view.eye, target=view.target, fov=view.fov, **clip))
    return pictures


def reel_chapters(shots):
    from ocean_review import TITLES

    # Jump past the dissolve so a paused selection shows only its own shot.
    return [dict(frame=shots[i - 1].first + shots[i - 1].frames if i else shot.first, title=TITLES[shot.name])
            for i, shot in enumerate(shots)]


def sky_reels(run, dest, showcase):
    """可选的两部海天影片共用各自的剪辑记录和章节起点。"""
    if showcase is None:
        return []
    from ocean_review import MOVIES, frame_at, video
    from ocean_showcase import checked_report

    reels = []
    films = {key: (title, shots) for key, title, shots in MOVIES}
    for key in ("ocean-sky", "fft-sky"):
        title, shots = films[key]
        path = showcase / (key + ".mp4")
        report = checked_report(path, shots)
        reserve(run, 24 + (path.stat().st_size + 2**20 - 1) // 2**20)
        copy(path, dest / path.name)
        require(digest(dest / path.name) == report["sha256"], f"成片摘要变化 {key}")
        cover = next((s for s in shots if s.name == "coast"), shots[0])
        with video(dest / path.name, report["fps"], report["frames"]) as cap:
            pixels = frame_at(cap, cover.first + cover.frames // 2)
        poster = key + ".jpg"
        Image.fromarray(pixels[:, :, ::-1]).resize((640, 360), Image.Resampling.LANCZOS).save(
            dest / poster, quality=94)
        reels.append(dict(title=title, movie=path.name, poster=poster, frames=report["frames"], fps=report["fps"],
                          chapters=reel_chapters(shots)))
    return reels


def copy_previous(dest, previous):
    """仅配对两次验片中帧号和画幅均相同的实拍原图。"""
    if not previous:
        return {}
    proof = read(previous / "Observatory.json")
    require((proof["frames"], proof["fps"], proof["warmup"], proof["width"], proof["height"]) ==
            (DIVE.frames, DIVE.fps, DIVE.warmup, 1920, 1080), "参照影片时基或尺寸不同")
    frames = {s["name"]: s["frame"] for s in proof["stills"]}
    hashes = {}
    for index, key, _ in STILLS:
        name = "still-" + key
        image = previous / (name + ".png")
        require(frames.get(name) == index - DIVE.warmup and digest(image) == proof["sha256"][image.name],
                f"参照图时间或摘要不符 {name}")
        target = dest / ("prior-" + key + ".png")
        copy(image, target)
        hashes[target.name] = proof["sha256"][image.name]
    return hashes


def comparison_reels(run, dest, previous, folder, inputs):
    """配对两次下潜。固定相机另查旧工程副本、镜头参数和录制时钟。"""
    if not folder:
        return []
    require(previous is not None, "同步影片需要上一版验片目录")
    prior = read(previous / "Observatory.json")
    original = previous / "underwater.mp4"
    require(digest(original) == prior["sha256"][original.name], "上一版影片摘要不符")
    reels = []

    def add(key, name, title, reference, current, poster, count, chapters):
        movie = folder / (name + ".mp4")
        proof = read(folder / (name + ".json"))
        require(proof["inputs"] == [digest(reference), digest(current)] and proof["sha256"] == digest(movie)
                and (proof["frames"], proof["rate"], proof["width"], proof["height"]) == (count, DIVE.fps, 1920, 656),
                f"{title}对照片来源或规格不符")
        reserve(run, math.ceil(movie.stat().st_size / 2**20) + 1)
        copy(movie, dest / movie.name)
        reels.append(dict(comparison=key, title=title, movie=movie.name, poster=poster, frames=count,
                          fps=DIVE.fps, sources=proof["inputs"], width=1920, height=656,
                          comparisonLabel="同一时间码" if key == "film" else "同一机位",
                          chapters=[dict(frame=f, title=t) for f, t in chapters]))

    add("film", "paired", "完整下潜", original, dest / "underwater.mp4", "still-station.jpg", DIVE.frames,
        DIVE_CHAPTERS)
    for view in WATER_VIEWS:
        name = "paired-" + view.name
        if not any((folder / (name + ext)).exists() for ext in (".mp4", ".json")):
            continue
        reference = motion_file(folder / "previous-closeups", view)
        old = read(reference.parent / "inputs.json")
        meta = read(reference.parent / "verification.json")
        report = reference.parent / "runtime.json"
        shot, _ = sequence(view)
        require(old["source"] == prior["sourceProject"] and meta["shot"] == shot.record()
                and all(old[k] == inputs[k] for k in ("player", "shaders", "libraries"))
                and meta["runtime"] == digest(report) and meta["sha256"] == digest(reference),
                f"{view.title}的复拍输入或机位记录有变化")
        view.verify(read(report), count=shot.warmup + shot.frames)
        add(view.name, name, view.title, reference, dest / ("reef-" + reference.name),
            "reef-" + view.name + ".jpg", shot.frames, [(0, view.title)])
    return reels


def verify_plates(samples, extinction):
    """从标板读数重新计算偏差，避免套用另一种水体的测量记录。"""
    require([s["metres"] for s in samples] == [2, 7, 15] and len(extinction) == 3
            and all(math.isfinite(k) and k >= 0 for k in extinction), "标板距离或消光系数不符")
    for sample in samples:
        expected = [math.exp(-sample["metres"]*k) for k in extinction]
        values = sample["linear"]
        require(len(values) == 3 and all(0 <= v <= 1 for v in values), "标板通道值无效")
        error = max(abs(v-t) for v, t in zip(values, expected))
        require(error <= .01 and math.isclose(error, sample["error"], abs_tol=1.e-7),
                "标板读数与介质参数不符")


def verify_plate_image(image, samples):
    """直接复算交付原图上同一位置的四乘四像素中位数。"""
    pixels = image.convert("RGB")
    for sample in samples:
        x, y = sample["pixel"]
        require(2 <= x <= pixels.width - 2 and 2 <= y <= pixels.height - 2, "透射标板采样越界")
        patch = [pixels.getpixel((i, j)) for i in range(x-2, x+2) for j in range(y-2, y+2)]
        raw = [median(channel) for channel in zip(*patch)]
        require(raw == sample["raw"], "透射标板原图与测量读数不一致")
        rgb = [v/255. for v in raw]
        values = [v/12.92 if v <= .04045 else ((v+.055)/1.055)**2.4 for v in rgb]
        require(all(math.isclose(s, v, abs_tol=1.e-7) for s, v in zip(values, sample["linear"])),
                "透射标板原图与线性值不一致")


def plates(folder, dest, profile, extinction):
    samples = read(folder / "measurement.json")
    verify_plates(samples, extinction)
    if profile == "markers":
        require(samples[-1]["linear"][0] < .02, "默认介质红光衰减不足")
    image = profile + ".png"
    copy(sorted((folder / "frames").glob("frame_*.png"))[-1], dest / image, (960, 540))
    with Image.open(dest / image) as picture:
        verify_plate_image(picture, samples)
    return dict(profile=profile, image=image, extinction=extinction, samples=samples)


def render_page(dest, profiles, stills, reels, rows, closeups=(), previous=False):
    anchors = {"still-" + key: number for number, key, _ in STILLS}
    anchors["lamp-shadow"] = 1014
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf8")
    for token, value in {"MEASUREMENTS": profiles, "STILLS": stills, "REELS": reels, "CLOSEUPS": closeups, "PREVIOUS": previous,
                         "HEIGHTS": [round(r["camera"][1], 4) for r in rows[DIVE.warmup:]],
                         "FRAME_IDS": {k: n - DIVE.warmup for k, n in anchors.items()}}.items():
        pattern = "__" + token + "__"
        require(template.count(pattern) == 1, f"验片页模板缺少 {token}")
        template = template.replace(pattern, json.dumps(value, ensure_ascii=False, separators=(",", ":")))
    (dest / "Observatory.html").write_text(template, encoding="utf8")


def assemble(run, name, movie, controls, paths, buoys, coast, showcase=None, closeups=None, previous=None,
             paired=None):
    require(name and Path(name).name == name and name not in (".", ".."), "目标目录名无效")
    extra = 9 * len(STILLS) if previous else 0
    if closeups:
        views = gallery_views(closeups)
        extra += 9 * len(views)
        for view in views:
            path = motion_file(closeups, view)
            if path.is_file():
                extra += 1 + path.stat().st_size // 2**20
    reserve(run, 410 + extra)
    proof = read(movie / "underwater.json")
    review = read(movie / "verification.json")
    source = movie / "underwater"
    route = read(source / "runtime.json")
    baseline = read(controls / "compare/shadow/inputs.json")
    require(digest(movie / "underwater.mp4") == proof["sha256"] == review["source"]
            and digest(source / "runtime.json") == proof["runtime"]
            and digest(source / "png-sha256.json") == proof["pictures"]
            and trajectory(route, DIVE) == proof["trajectory"], "影片、轨迹或原始帧记录不一致")
    require(review["comparedFrames"] == baseline["frames"] and baseline["frames"] == list(CONTROL_FRAMES)
            and proof["inputs"]["source"] == project_inputs(ENGINE / "projects" / DIVE.project)
            and all(proof["inputs"][k] == baseline[k] for k in ("source", "shaders", "player")),
            "工程、着色器或逐像素对照组不一致")
    rows = route["routeFrames"]
    pictures = read(source / "png-sha256.json")
    for index, _, _ in STILLS:
        require(digest(source / "frames" / f"frame_{index:06d}.png") == pictures[index], "关键帧发生变化")
    dest = run / name
    dest.mkdir()
    axis_rows = read(controls / "axis/shadow/runtime.json")["routeFrames"]

    def picture(mode, index, filename, axis=False):
        root = paths if mode == "paths" else controls / ("axis" if axis else "compare") / mode
        info = read(root / "inputs.json")
        require(all(info[k] == baseline[k] for k in ("player", "source", "shaders")) and info["coaxial"] == axis,
                f"对照输入不一致 {mode}")
        frames = read(root / "runtime.json")["routeFrames"]
        ref = axis_rows if axis else rows
        require(len(ref) > index and len(frames) > index, f"对照路线过短 {mode}")
        match_route(ref[:len(frames)], frames[:len(ref)], mode)
        file = f"view-{index:04d}.png"
        path = root / "captures" / file
        require(digest(path) == read(root / "checksums.json")[file], f"对照图已变化 {path}")
        copy(path, dest / (filename + ".png"))

    for mode, index in GUIDES:
        picture(mode, index, "guide-" + mode)
    for mode in LAMP:
        picture(mode, 1014, "lamp-" + mode)
    for mode in DETAIL:
        picture(mode, 876, "detail-" + mode)
    for mode, index in HABITAT:
        picture(mode, index, "detail-" + mode)
    for mode in AXIS:
        picture(mode, 88, "axis-" + mode, axis=True)
    for mode in ("old", "flat", "new"):
        filename = f"buoy-{mode}.png"
        copy(buoys / filename, dest / filename)
    for mode in ("clear", "shadow"):
        copy(controls / "air-lab" / mode / "frames/frame_000003.png", dest / f"air-{mode}.png", (768, 512))
    neutral = plates(controls / "water-markers", dest, "markers", [.28, .10, .055])
    profiles = [neutral]
    lagoon = controls / "water-lagoon"
    if lagoon.exists():
        scene = read(source / "project/assets/underwater.azurelevel")
        ocean = next(n for n in scene["nodes"] if n["id"] == "ocean")
        medium = ocean["components"]["azure.water-medium"]["data"]
        extinction = [a + s for a, s in zip(medium["absorptionPerMeter"], medium["scatteringPerMeter"])]
        for group in (lagoon, controls / "water-markers"):
            snapshot = read(group / "inputs.json")
            require(all(snapshot[k] == proof["inputs"][k] for k in ("player", "shaders", "libraries", "source"))
                    and snapshot["project"] == project_inputs(group / "project"), "标板与影片的输入不一致")
        profiles.insert(0, plates(lagoon, dest, "lagoon", extinction))
    copy(movie / "underwater.mp4", dest / "underwater.mp4")
    write(dest / "Ocean-inventory.json", inventory(coast))
    export_frames(dest, rows[DIVE.warmup:], review["samples"])
    stills = make_stills(dest, movie)
    reels = sky_reels(run, dest, showcase)
    gallery = make_closeups(dest, closeups, baseline, controls / "compare/shadow/project/assets/underwater.azurelevel")
    prior = copy_previous(dest, previous)
    reels.extend(comparison_reels(run, dest, previous, paired, proof["inputs"]))
    render_page(dest, profiles, stills, reels, rows, gallery, bool(prior))
    hashes = {path.name: digest(path) for path in sorted(dest.iterdir())}
    write(dest / "Observatory.json", dict(sha256=hashes, frames=DIVE.frames, fps=DIVE.fps, warmup=DIVE.warmup,
          width=1920, height=1080, lamp=1014, detail=876, boundary=277, up=1474, axis=88, markers=neutral["samples"], profiles=profiles,
          stills=stills, closeups=gallery, route=proof["trajectory"], player=proof["inputs"]["player"], controlPlayer=baseline["player"],
          sourceProject=baseline["source"], identicalShaders=len(baseline["shaders"]), pictures=proof["pictures"],
          reels=reels, previous=prior, verification={k: v for k, v in review.items() if k != "samples"}))
    print(dest, len(hashes), "verified files", proof["sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--name", default="observatory-review")
    parser.add_argument("--movie", required=True, type=Path)
    parser.add_argument("--controls", required=True, type=Path, help="包含 compare、axis、air-lab 和 water-markers 的目录")
    parser.add_argument("--paths", required=True, type=Path, help="水程诊断组的 paths 目录")
    parser.add_argument("--buoys", required=True, type=Path, help="包含 buoy-old、buoy-new 和 buoy-flat 原图的目录")
    parser.add_argument("--coast", required=True, type=Path, help="风化礁石工程副本")
    parser.add_argument("--showcase", type=Path, help="可选的海天五镜与远海成片及对应 JSON 所在目录")
    parser.add_argument("--closeups", type=Path, help="可选的独立礁区近景目录")
    parser.add_argument("--previous", type=Path, help="可选的上一轮验片目录，用于同一时间码的原图对比")
    parser.add_argument("--paired", type=Path, help="可选的并排影片及其来源与时基记录")
    args = parser.parse_args()
    assemble(args.run.resolve(), args.name, args.movie, args.controls, args.paths, args.buoys, args.coast,
             args.showcase, args.closeups, args.previous, args.paired)

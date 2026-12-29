"""核对实拍、分层和测量输入，汇总到 Windows 试玩包所在目录。"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import struct
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from plates import PASSES, SHOTS, check_shot_passes
from portable import display_samples
from response import compare
from stability import spatial
from reel import ENGINE, SOURCE, SHOT, digest, inputs, require, reserve, write


def read(path):
    return json.loads(path.read_bytes())


def match(root, expected):
    observed=read(root/"inputs.json")
    for key,value in expected.items():
        require(value==observed[key], f"{root.name} 的 {key} 与交付内容不一致")


def copy(src, target, signature=None):
    sha=digest(src)
    if signature:
        require(sha==signature, f"{src.name} 与采集记录不符")
    if target.exists():
        require(sha==digest(target), f"{target} 已存在其他内容")
    else:
        shutil.copyfile(src,target)
    require(digest(target)==sha, f"{target} 复制不完整")


def picture(src, dest, signature):
    with src.open("rb") as stream:
        header=stream.read(24)
    require(header.startswith(b"\x89PNG\r\n\x1a\n") and struct.unpack(">II",header[16:24])==(1920,1080),
            f"{src} 不是原尺寸截图")
    copy(src,dest,signature)


def source_kit(run, output, expected):
    """打包实际运行资产及可编辑制作输入。排除引擎、缓存、临时文件和本机配置。"""
    authoring=SOURCE/"authoring"
    model=read(authoring/"assets.json")
    names={**expected["project"]}
    for name in ["swatch.azureproject","GAME-GUIDE.md","QUALITY.json","authoring/README.md",
                 "authoring/assets.json","authoring/manifest.py","authoring/ember.blend",
                 "authoring/export_mesh.py","authoring/grove.py","authoring/panda.py"]:
        names[name]=digest(SOURCE/name)
    names["README.md"]=digest(SOURCE/"SourceGuide.md")
    require(all(names["assets/"+k]==v["sha256"] for k,v in model["outputs"].items()),
            "网格文件和制作清单不一致")
    for k,sha in model["inputs"].items():
        require("authoring/"+k in names,"制作清单包含额外的输入")
        payload=(authoring/k).read_bytes()
        if k.endswith(".py"):
            payload=payload.replace(b"\r\n",b"\n")
        require(hashlib.sha256(payload).hexdigest()==sha,"制作输入发生变化 "+k)
    archive=run/"EmberGrove-Source.zip"
    with ZipFile(archive,"w") as kit:
        for name in sorted(names):
            src=SOURCE/("SourceGuide.md" if name=="README.md" else name)
            info=ZipInfo("ember-grove/"+name)
            info.create_system=3
            info.external_attr=0o100644<<16
            kit.writestr(info,src.read_bytes(),compress_type=ZIP_DEFLATED,compresslevel=9)
    with ZipFile(archive) as kit:
        require(len(kit.infolist())==len(names),"工程包条目不全")
        for name,sha in names.items():
            require(hashlib.sha256(kit.read("ember-grove/"+name)).hexdigest()==sha,
                    "工程包内容不符 "+name)
    copy(archive,output/archive.name)
    return {"name":archive.name,"bytes":archive.stat().st_size,"sha256":digest(archive),"files":len(names)}


def plate_set(sets, out, expected):
    seen=set()
    for mode in PASSES:
        folder=sets/mode
        match(folder,expected)
        require(read(folder/"validation.json")["passed"], f"{mode} 未通过回放")
        require(read(folder/"inputs.json")["shots"]=={str(k):v for k,v in SHOTS.items()}, "机位帧不一致")
        check_shot_passes(folder,mode)
        evidence=read(folder/"pictures.json")
        for shot in SHOTS.values():
            sha=evidence[shot]
            require(sha not in seen, "机位或图层重复")
            seen.add(sha)
            picture(folder/"captures"/(shot+".png"), out/f"{shot}-{mode}.png", sha)


def measurements(sets, expected):
    rows=[]
    breakdown=[]
    device=None
    count=None
    discarded=None
    for mode,label in [("mesh","底模"), ("low","131,072"), ("default","262,144"), ("high","524,288")]:
        folder=sets/mode
        match(folder,expected)
        row=read(folder/"result.json")
        require(row["mode"]==mode and "strandsMs" in row and row["samples"]>=300, "测量样本不完整")
        if device is None:
            device,count,discarded=row["device"],row["samples"],row["discarded"]
        require((device,count,discarded)==(row["device"],row["samples"],row["discarded"]),
                "设备或样本数不一致")
        fmt=lambda v: f"{v:.2f} ms"
        rows.append([label, "—" if mode=="mesh" else fmt(row["strandsMs"]["median"]),
                     fmt(row["gpuMs"]["median"]),fmt(row["gpuMs"]["p95"])])
        costs=["—"]*3
        if mode!="mesh":
            timings=[row["guidesMs"],row["passes"]["strands.ribbons"],row["passes"]["strands.resolve"]]
            require(all(t["count"]==count for t in timings), "分项计时帧数不一致")
            costs=[f"{t['median']:.3f}" for t in timings]
        breakdown.append([label,*costs,f"{row['cpuWorkMs']['p95']:.2f}"])
    setup=(f"{device} · 1920 × 1080 · Vulkan 离屏。每档预热 {discarded} 帧，采样 {count} 帧。"
           "毛发与整帧 GPU 耗时取中位数，末列为第 95 百分位。")
    return dict(setup=setup,rows=rows,breakdown=breakdown)


def window_run(folder, archive_sha, device, limit):
    require(read(folder/"launch.json")["archive"]==archive_sha,"窗口运行的包与交付文件不同")
    timing=read(folder/"result.json")
    require(timing["mode"]=="window" and timing["device"]==device and timing["frames"]>=720
            and timing["presentMode"]!="OFFSCREEN" and timing["presentReturnMs"]["count"]>=100
            and timing["limit"]==limit and timing["viewport"]==[1920,1080],
            "窗口分辨率、帧率上限或窗口样本不符")
    present=read(folder/"timing.json").get("presentTiming")
    timing["display"]=display_samples(present,timing["discarded"],timing["frames"])
    # Non-overlapping intervals make gaps auditable. Never average the surviving
    # blocks as a replacement for a complete observation of the full sequence.
    if present:
        blocks=[]
        for start in range(timing["discarded"],timing["frames"]-119,120):
            span={"series":[s for s in present["series"] if start<s["frame"]<=start+120]}
            sample=display_samples(span,start,start+120)
            cell=dict(start=start+1,end=start+120,nonzero=sample["nonzero"])
            if "reportsPerSecond" in sample:
                cell["reportsPerSecond"]=sample["reportsPerSecond"]
            blocks.append(cell)
        timing["display"]["blocks"]=blocks
    return timing


def window_description(window):
    display=window["display"]
    count=window["frames"]-window["discarded"]
    text=(f"上限 {window['limit']} 帧/秒，采样 {count:,} 帧。"
          f"整帧 GPU P95 为 {window['gpuMs']['p95']:.2f} ms。")
    labels={"first-pixel-out":"首像素输出","first-pixel-visible":"首像素可见"}
    stage=labels.get(display.get("stage"))
    if (stage and display.get("nonzero")==count and display.get("stageIntervalMs",{}).get("count")==count-1
            and display.get("firstFrame")==window["discarded"]+1 and display.get("lastFrame")==window["frames"]):
        return (text+f"按驱动的{stage}时间戳计算，平均为 {display['reportsPerSecond']:.1f} 帧/秒，"
                f"间隔 P95 为 {display['stageIntervalMs']['p95']:.2f} ms。")
    return (text+f"呈现调用平均每秒返回 {window['presentReturnsPerSecond']:.1f} 次，"
            f"返回间隔 P95 为 {window['presentReturnMs']['p95']:.2f} ms。"
            f"驱动有效时间戳 {display.get('nonzero',0):,} 份，无法核算完整送显帧率。")


def operating_conditions(run, args, expected, archive, device):
    routes={}
    for name in ("portrait","ear","interactive","tour","dense-ear","dense-stroke","session"):
        group={"tour":args.tour, "session":args.sustained}.get(name, args.dense if name.startswith("dense-") else args.angles)
        folder=run/"measure"/group/name
        match(folder,expected)
        row=read(folder/"result.json")
        verify_count={"tour":1440, "session":7200}.get(name, 300)
        require(row["mode"]==name and row["device"]==device and row["samples"]>=verify_count,
                f"{name} 未在相同设备完成采样")
        if name=="dense-stroke":
            require(row["pointerSteps"]>0, "缺少指针回放")
        if name=="session":
            require(len(row["rounds"])==3 and all(x["gpuMs"]["count"]==2400 for x in row["rounds"]),
                    "连续运行采样不完整")
        routes[name]=row
    archive_sha=digest(archive)
    timing=window_run(run/"portable"/args.window,archive_sha,device,60)
    medium=window_run(run/"portable"/args.middle_window,archive_sha,device,90)
    high=window_run(run/"portable"/args.high_window,archive_sha,device,120)
    require(timing["vsync"]==medium["vsync"]==high["vsync"] and
            timing["presentMode"]==medium["presentMode"]==high["presentMode"],
            "窗口呈现方式发生变化")
    baselines=run/"plates"/args.interaction
    for name in ("pet","control","air"):
        match(baselines/name,expected)
    return dict(routes=routes,window=timing,middleWindow=medium,highWindow=high,guideResponse=compare(baselines))


def report(run, args, expected, output, movie, archive):
    # Keep the measurements useful after transient logs and timing traces expire.
    def signature(table):
        data=json.dumps(table,sort_keys=True,ensure_ascii=False,separators=(",",":")).encode()
        return hashlib.sha256(data).hexdigest()
    record={"schemaVersion":1,"scene":"ember-grove","resolution":[1920,1080],"guides":2560,
            "simulationHz":120,"player":expected["player"],"movie":movie,"archive":digest(archive)}
    game=output/"EmberGrove"
    record["distribution"]={"manifest":digest(game/"game_manifest.json"),
                            "launcher":digest(game/"暮林小熊猫.exe"),
                            "archiveBytes":archive.stat().st_size,
                            "gameBytes":sum(f["size"] for f in read(game/"game_manifest.json")["files"]
                                            if f["path"].startswith("game/")),
                            "assets":len(expected["project"])-1,
                            "shaderPrograms":len(expected["shaders"]),"libraries":len(expected["libraries"])}
    for field in ("project","shaders","libraries"):
        record[field]=signature(expected[field])
    record["assets"]=read(SOURCE/"authoring/assets.json")
    record["sourceKit"]=source_kit(run,output,expected)
    record["offscreen"]=[read(run/"measure"/args.measure/name/"result.json")
                         for name in ["mesh","low","default","high"]]
    record.update(operating_conditions(run,args,expected,archive,record["offscreen"][0]["device"]))
    reference=run/"stability"/args.stability
    for name in ("ear","swatch"):
        meta=read(reference/name/"inputs.json")
        require(meta["source"]==expected["project"],"静态测试的源工程不符")
        require(all(meta[key]==expected[key] for key in ("player","shaders","libraries")),"静态测试的运行时不符")
    swatch=reference/"swatch"
    test=read(swatch/"result.json")
    require(test["scene"]=="plain-velvet" and test["guides"]==["strands.guides.swatch"],"绒面样件未运行")
    png="surface-121.png"
    picture(swatch/"captures"/png,output/"swatch.png",test["files"][png])
    record["staticEar"]=read(reference/"ear/result.json")["temporal"]
    record["edgeReference"]=spatial(reference,run/"stability"/args.contour,expected)
    record["images"]={p.name:digest(p) for p in sorted((output/"media").glob("*.png"))}
    record["images"]["swatch.png"]=digest(output/"swatch.png")
    (output/"motion").mkdir(exist_ok=True)
    for group in ("control","pet","air"):
        folder=run/"plates"/args.interaction/group
        require(read(folder/"validation.json")["passed"], "引导丝操作回放未通过")
        require(read(folder/"inputs.json")["shots"]=={"28":"before","44":"during","120":"after"},
                "引导丝对照帧次不符")
        for shot in ("during","after"):
            relative=f"motion/{group}-{shot}.png"
            signature=read(folder/"pictures.json")[shot]
            picture(folder/"captures"/(shot+".png"),output/relative,signature)
            record["images"][relative]=signature
    (output/"edges").mkdir(exist_ok=True)
    frame=record["edgeReference"]["frame"]
    for mode,key in (("single","single"),("ear","temporal"),("super","super")):
        folder=(reference if mode=="ear" else run/"stability"/args.contour)/mode
        name=f"surface-{frame:03d}.png"
        signature=read(folder/"result.json")["files"][name]
        relative=f"edges/{key}.png"
        picture(folder/"captures"/name,output/relative,signature)
        record["images"][relative]=signature
    write(reference/"report.json",record)
    copy(reference/"report.json",output/"report.json")
    return record


def publish(args):
    run=args.run.resolve()
    require(run.parent==(ENGINE/"build/runs").resolve() and (run/"budget.json").is_file(),"请指定受管任务")
    reserve(run,320)
    out=ENGINE/"dist/ember-grove"
    game=out/"EmberGrove"
    for name in (args.plates,args.measure,args.reel,args.stability,args.tour,args.angles,args.dense,args.sustained,
                 args.window,args.middle_window,args.high_window,args.interaction,args.contour):
        require(name==Path(name).name and name not in ("",".",".."), "请使用任务目录名")
    player=game/"bin/AzurePlayer.exe"
    expected=inputs(player,SOURCE)
    bundle=out/"EmberGrove.zip"
    require(bundle.is_file() and (game/"暮林小熊猫.exe").is_file(), "缺少可移动试玩包")
    require(read(game/"game/project.azureproject")==read(SOURCE/"project.azureproject"),"试玩与拍摄的工程配置不同")
    for name,sha in expected["project"].items():
        if name.startswith("assets/"):
            require(digest(game/"game"/name)==sha, f"试玩版与拍摄的 {name} 不一致")
    for doc in ("GAME-GUIDE.md","QUALITY.json"):
        require(digest(game/doc)==digest(SOURCE/doc), f"{doc} 与交付目录不一致")
    movie=run/"reel"/args.reel
    match(movie,expected)
    verified=read(movie/"verified.json")
    require(verified["shots"]==[SHOT.record()] and verified["fps"]==60 and verified["frames"]==1440,
            "必须先完成 24 秒视频解码")
    require(len(verified["keyframes"])==20 and verified["continuity"]["pairs"]==1439,
            "视频关键帧或连续帧检查不完整")
    require(verified["overlay"]["frames"]==1440 and not verified["overlay"]["found"],
            "演示中出现试玩标识")
    results=measurements(run/"measure"/args.measure,expected)
    media=out/"media"
    media.mkdir(exist_ok=True)
    plate_set(run/"plates"/args.plates,media,expected)
    data=report(run,args,expected,out,verified,bundle)
    results["kit"]=f"下载 Blender 源文件和工程 · {data['sourceKit']['bytes']/2**20:.2f} MiB ↓"
    edge=data["edgeReference"]
    static=data["staticEar"]
    results["edge"]=(f"以超采样画面作参照，在 {edge['highContrastPixels']:,} 个高反差像素上，"
                     f"单帧与时序重建的平均绝对亮度差分别为 {edge['single']['meanAbsoluteLuma']:.2f} 和 "
                     f"{edge['temporal']['meanAbsoluteLuma']:.2f}，量程为 0 至 255。"
                     f"时序模式另取 {static['frames']} 帧，固定高反差区域相邻帧平均绝对亮度差为 "
                     f"{static['meanAbsoluteLuma']:.5f}。")
    tour=data["routes"]["tour"]
    results["tour"]=(f"完整镜头共 {tour['samples']:,} 帧。关闭逐遍计时，整帧 GPU 中位数为 "
                     f"{tour['gpuMs']['median']:.2f} ms，P95 为 {tour['gpuMs']['p95']:.2f} ms。"
                     f"GPU 超过 16.6 ms 的有 {tour['gpuOver16_6']} 帧，"
                     f"CPU 工作时间超过 8 ms 的有 {tour['cpuOver8']} 帧。")
    results["window"]=window_description(data["window"])
    results["middleWindow"]=window_description(data["middleWindow"])
    results["highWindow"]=window_description(data["highWindow"])
    session=data["routes"]["session"]
    peak=max(row["cpuWorkMs"]["max"] for row in data["offscreen"])
    results["sustained"]=(f"连续 3 轮切换演示、特写、密度和分层，共 {session['samples']:,} 帧。"
                          f"GPU P95 为 {session['gpuMs']['p95']:.2f} ms，"
                          f"超过 16.6 ms 的有 {session['gpuOver16_6']} 帧。"
                          f"CPU 工作 P95 为 {session['cpuWorkMs']['p95']:.2f} ms，"
                          f"超过 8 ms 的有 {session['cpuOver8']} 帧。")
    results["outliers"]=f"上方四档短测中，CPU 工作时间的最大值为 {peak:.2f} ms。"
    response=data["guideResponse"]
    results["motion"]={}
    for name in ("during","after"):
        results["motion"][name]=(f"与同帧轻风组对照，抚摸组平均差为 "
                                 f"{response['pet'][name]['meanMaxChannel']:.4f}，"
                                 f"阵风组为 {response['air'][name]['meanMaxChannel']:.4f}。")
    results["angles"]="默认密度下，整帧 GPU P95 为" + "、".join(
        f"{label} {data['routes'][name]['gpuMs']['p95']:.2f} ms"
        for name,label in (("portrait","脸颊"),("ear","耳尖阵风"),("interactive","交互环绕"))) + "。"
    results["dense"]=(f"524,288 根时，耳尖阵风的整帧 GPU P95 为 "
                      f"{data['routes']['dense-ear']['gpuMs']['p95']:.2f} ms，"
                      f"近景抚摸与阵风同时进行时为 {data['routes']['dense-stroke']['gpuMs']['p95']:.2f} ms。")
    copy(movie/"EmberGrove.mp4",out/"EmberGrove.mp4",verified["sha256"])
    script=run/"measure"/args.measure/"measurements.js"
    script.write_text("window.measurements = "+json.dumps(results,ensure_ascii=False,indent=2)+";\n",encoding="utf-8")
    copy(script,out/"measurements.js")
    for name in ["compare.js","grove.css","index.html"]:
        copy(SOURCE/"review"/name,out/name)
    # The optional high-refresh entry sits beside the original game manifest and ZIP.
    startup=(SOURCE/"review/HighRefresh.cmd").read_text(encoding="ascii")
    require((game/"start-game.cmd").is_file() and "runtime.maxFrameRate=120" in startup,
            "高帧率启动入口不完整")
    (run/"HighRefresh.cmd").write_text(startup,encoding="ascii",newline="\r\n")
    copy(run/"HighRefresh.cmd",out/"HighRefresh.cmd")
    files=[bundle,out/data["sourceKit"]["name"],
           out/"HighRefresh.cmd",out/"EmberGrove.mp4",out/"measurements.js",out/"compare.js",out/"grove.css",out/"index.html",
           out/"report.json",out/"swatch.png",
           *sorted(media.glob("*.png")),*sorted((out/"edges").glob("*.png")),
           *sorted((out/"motion").glob("*.png"))]
    require(len(files)==37, "交付目录中有额外或缺失图片")
    publication=dict(plates=args.plates,measure=args.measure,reel=args.reel,game=digest(game/"game_manifest.json"),
                     files={p.relative_to(out).as_posix():digest(p) for p in files})
    checksums=run/"SHA256SUMS.txt"
    checksums.write_text("".join(f"{sha}  {path}\n" for path,sha in publication["files"].items()),
                         encoding="utf-8",newline="\n")
    copy(checksums,out/checksums.name)
    write(run/"publication.json",publication)
    print(out, len(files), "verified files")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--stability",default="proof")
    parser.add_argument("--angles",default="angles")
    parser.add_argument("--dense",default="dense")
    parser.add_argument("--tour",default="tour")
    parser.add_argument("--sustained",default="sustained")
    parser.add_argument("--window",default="window1")
    parser.add_argument("--middle-window",default="window90")
    parser.add_argument("--high-window",default="window120")
    parser.add_argument("--interaction",default="interaction")
    parser.add_argument("--contour",default="contour")
    for name in ("--plates","--measure","--reel"):
        parser.add_argument(name,required=True)
    publish(parser.parse_args())

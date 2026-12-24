"""流式读取原生 1080p PNG 序列，逐帧验证后送到编码器。"""
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import subprocess
import threading
import time

from PIL import Image

PNG_END = b"\0\0\0\0IEND\xaeB\x60\x82"
MIB = 1 << 20
SPOOL_LIMIT = 128 * MIB
VIDEO_LIMIT = 340 * MIB
FRAME_TIMEOUT = 40
# Limit wall-clock production so the encoder can consume each lossless PNG.
# Simulation steps and video timestamps stay at the requested capture rate.
PRODUCER_RATE = 18


def require(condition, message):
    if not condition:
        raise ValueError(message)


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2)+"\n", encoding="utf8")


def pipe_command(executable, movie, rate, options):
    return [executable, "-nostdin", "-n", "-v", "error", "-xerror", "-err_detect", "crccheck+explode",
            "-f", "image2pipe", "-framerate", str(rate), "-threads", "4", "-c:v", "png", "-i", "pipe:0",
            "-fps_mode", "passthrough", *options, "-fs", str(VIDEO_LIMIT), str(movie)]


def frame_bytes(path, producer, deadline):
    """四个独立写入线程可能乱序结束。只接收本序号已经封尾的图像。"""
    stopped = False
    while True:
        try:
            with path.open("rb") as handle:
                size = handle.seek(0, os.SEEK_END)
                require(size <= 9*MIB, f"原生帧异常过大 {path.name}")
                if size >= len(PNG_END):
                    handle.seek(-len(PNG_END), os.SEEK_END)
                    if handle.read()==PNG_END:
                        handle.seek(0)
                        data = handle.read()
                        with Image.open(BytesIO(data)) as image:
                            require(image.size==(1920,1080) and image.mode=="RGBA" and image.format=="PNG",
                                    f"原生图像格式不符 {path.name}")
                            image.verify()
                        return data
        except (FileNotFoundError, PermissionError):
            pass
        if stopped or time.monotonic()>=deadline:
            raise RuntimeError(f"未收到完整原生帧 {path.name}，Player 退出码 {producer.poll()}")
        stopped = producer.poll() is not None
        time.sleep(.004)


def watch_spool(frames, keep, producer, consumer, stop, errors, stats):
    """约束待编码文件的实际占用，编码器退出或停滞时保护受管卷。"""
    progress = stats["sentFrames"]
    last = time.monotonic()
    try:
        while not stop.wait(stats["samplingSeconds"]):
            sent = stats["sentFrames"]
            if sent != progress:
                progress, last = sent, time.monotonic()
            elif time.monotonic() - last >= FRAME_TIMEOUT:
                raise RuntimeError(f"原图采集或编码停滞，已处理 {sent} 帧")
            if consumer.poll() not in (None, 0):
                raise RuntimeError(f"编码器提前退出，已处理 {sent} 帧")
            pending = 0
            for path in frames.glob("frame_*.png"):
                if path.name not in keep:
                    try:
                        pending += path.stat().st_size
                    except FileNotFoundError:
                        pass
            stats["peakBytes"] = max(pending, stats["peakBytes"])
            if pending>SPOOL_LIMIT:
                raise RuntimeError(f"待编码 PNG 达 {pending} 字节，超过 {SPOOL_LIMIT//MIB} MiB")
    except Exception as exc:
        errors.append(exc)
        # Closing the reader also unblocks a full stdin pipe on the last frame.
        for child in (consumer, producer):
            if child.poll() is None:
                child.terminate()


def finish(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=3)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def record(root, shot, player_cmd, encode_cmd, keys):
    """只处理本次新建的帧序列。保留关键原图和完整逐帧摘要。"""
    frames = root / "frames"
    require(not frames.exists(), "流式录制需要全新的帧目录")
    count = shot.frames+shot.warmup
    keep = {f"frame_{i:06d}.png" for i in (*keys,count-1) if i<count}
    env = dict(os.environ, AZURERENDER_CAPTURE_WRITERS="4", AZURERENDER_CAPTURE_PNG="store")
    env["PATH"] = str(Path(player_cmd[0]).parent)+os.pathsep+env["PATH"]
    start = time.monotonic()
    pictures = []
    stats = dict(peakBytes=0, limitBytes=SPOOL_LIMIT, samplingSeconds=.2, sentFrames=0)
    errors, stop = [], threading.Event()
    with (root / "player.log").open("wb") as log, (root / "encode.log").open("wb") as encoding:
        consumer = subprocess.Popen(encode_cmd, stdin=subprocess.PIPE, stdout=encoding, stderr=encoding, cwd=root)
        try:
            producer = subprocess.Popen(player_cmd, stdout=log, stderr=subprocess.STDOUT, cwd=root, env=env)
            guard = threading.Thread(target=watch_spool,
                                     args=(frames, keep, producer, consumer, stop, errors, stats), daemon=True)
            guard.start()
            try:
                for i in range(count):
                    path = frames / f"frame_{i:06d}.png"
                    data = frame_bytes(path, producer, time.monotonic() + FRAME_TIMEOUT)
                    pictures.append(sha256(data).hexdigest())
                    if i>=shot.warmup:
                        require(consumer.stdin.write(data)==len(data), "编码管道写入不完整")
                    stats["sentFrames"] = i + 1
                    # This is a new, private spool. Retained originals are never modified.
                    if path.name not in keep:
                        for retry in range(10):
                            try:
                                path.unlink()
                                break
                            except PermissionError:
                                if retry==9:
                                    raise
                                time.sleep(.01)
                    if (i+1)%60==0:
                        print(f"{i+1}/{count} PNG, {time.monotonic()-start:.2f} s", flush=True)
                consumer.stdin.close()
                require(producer.wait(timeout=25)==0, "Player 退出异常")
                require(consumer.wait(timeout=25)==0, "视频编码失败")
            finally:
                stop.set()
                guard.join()
                finish(producer)
                write(root / "spool.json",stats)
                write(root / "png-sha256.json",pictures)
                if errors:
                    raise errors[0]
        finally:
            finish(consumer)
            if not consumer.stdin.closed:
                try:
                    consumer.stdin.close()
                except BrokenPipeError:
                    # Preserve the exception that stopped capture.
                    pass
    require(len(set(pictures[shot.warmup:]))==shot.frames, "正片存在重复原图")
    require({p.name for p in frames.glob("frame_*.png")}==keep, "原生关键帧不完整")
    for name in keep:
        require(sha256((frames/name).read_bytes()).hexdigest()==pictures[int(Path(name).stem.split("_")[1])], f"原生帧已改变 {name}")
    return sorted(keep)

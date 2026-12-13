"""Transcode an existing local recording to a separate, verified review directory.

Run with python -B -m tools.npr_room.repack_recording SOURCE CAPTURE RELEASE OUTPUT.
CAPTURE records sourceSHA256, playerSHA256, projectLockSHA256 and levelSHA256
at capture time. RELEASE supplies the three runtime hashes from independent
acceptance. The review directory must be new. This tool never publishes a shortcut.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

from .catalog_storage import publish_directory
from .launch_room_bundle import sha


RUNTIME = ("playerSHA256", "projectLockSHA256", "levelSHA256")


def verify_source(source, capture, release):
    for key in RUNTIME:
        digest = capture.get(key)
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest) or release.get(key) != digest:
            raise ValueError(f"Recording does not match release: {key}")
    if sha(source) != capture.get("sourceSHA256"):
        raise ValueError("Recording bytes do not match capture receipt")


def decode(ffmpeg, path):
    import cv2

    # Decode both streams with fatal errors enabled. Header counts alone can
    # survive a truncated media payload.
    command = [ffmpeg, "-nostdin", "-v", "error", "-xerror", "-abort_on", "empty_output_stream", "-threads", "2",
               "-i", str(path), "-map", "0:v:0", "-map", "0:a:0", "-fps_mode", "passthrough",
               "-nostats", "-progress", "pipe:1", "-f", "null", "-"]
    result = subprocess.run(command, stdout=subprocess.PIPE, check=True, timeout=120)
    counts = re.findall(rb"(?m)^frame=(\d+)", result.stdout)
    if not counts or int(counts[-1]) <= 0 or b"progress=end" not in result.stdout:
        raise ValueError("Missing final decode progress")
    frames = int(counts[-1])
    video = cv2.VideoCapture(str(path))
    try:
        size = [int(video.get(key)) for key in (cv2.CAP_PROP_FRAME_WIDTH, cv2.CAP_PROP_FRAME_HEIGHT)]
        fps = video.get(cv2.CAP_PROP_FPS)
        if not video.isOpened() or min(size) <= 0 or not fps > 0 or int(video.get(cv2.CAP_PROP_FRAME_COUNT)) != frames:
            raise ValueError("Decoded video and container metadata disagree")
        codec = int(video.get(cv2.CAP_PROP_FOURCC)).to_bytes(4, "little").decode("ascii", "replace")
        return dict(frames=frames, extent=size, fps=fps, codec=codec, seconds=frames / fps)
    finally:
        video.release()


def repack(source, capture_path, release_path, output):
    source = source.resolve(strict=True)
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    capture = json.loads(capture_path.read_bytes())
    release = json.loads(release_path.read_bytes())
    verify_source(source, capture, release)
    import imageio_ffmpeg

    ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
    before = decode(ffmpeg, source)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        stage = Path(work) / "review"
        stage.mkdir()
        movie = stage / "review.mp4"
        command = [ffmpeg, "-nostdin", "-v", "error", "-xerror", "-n", "-threads", "2", "-i", str(source),
                   "-map", "0:v:0", "-map", "0:a:0", "-map_metadata", "-1", "-fps_mode", "passthrough",
                   "-c:v", "libx264", "-threads", "4", "-crf", "16", "-pix_fmt", "yuv420p",
                   "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", str(movie)]
        subprocess.run(command, check=True, timeout=150)
        after = decode(ffmpeg, movie)
        if (after["codec"] not in ("avc1", "h264") or before["frames"] != after["frames"]
                or before["extent"] != after["extent"] or abs(before["fps"] - after["fps"]) > .001):
            raise ValueError("Unexpected output codec, frame count, geometry or frame rate")
        if capture != json.loads(capture_path.read_bytes()) or release != json.loads(release_path.read_bytes()):
            raise ValueError("Input receipts changed during encoding")
        verify_source(source, capture, release)
        result = {key: capture[key] for key in RUNTIME}
        result.update(sourceSHA256=capture["sourceSHA256"], outputSHA256=sha(movie),
                      source=before, output=after, ffmpeg=imageio_ffmpeg.get_ffmpeg_version())
        (stage / "receipt.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf8")
        publish_directory(stage, output)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "capture", "release", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    print(json.dumps(repack(args.source, args.capture, args.release, args.output), indent=2))

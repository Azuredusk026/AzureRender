"""Publish a GUID-keyed catalog of verified, local, relocatable audio assets."""
from __future__ import annotations

from collections import deque
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import io
import struct
import wave

from unity_music import vorbis_seconds


def _wave_size(data):
    # Some Unity recoveries leave both sizes unset in an otherwise canonical PCM stream.
    if (len(data) > 44 and data[:20] == b"RIFF\0\0\0\0WAVEfmt \x10\0\0\0"
            and data[20:22] == b"\1\0" and data[36:44] == b"data\0\0\0\0"):
        channels, rate, byte_rate, alignment, bits = struct.unpack_from("<HIIHH", data, 22)
        if (not channels or not rate or bits not in (8, 16, 24, 32) or alignment != channels * (bits // 8)
                or byte_rate != alignment * rate or (len(data)-44) % alignment):
            raise ValueError("Inconsistent PCM block size")
        return (data[:4] + struct.pack("<I", len(data)-8) + data[8:40] +
                struct.pack("<I", len(data)-44) + data[44:])
    return data


def _duration(data, extension):
    if extension == ".ogg":
        return vorbis_seconds(data)
    if extension == ".wav":
        with wave.open(io.BytesIO(data), "rb") as audio:
            frames, width, channels = audio.getnframes(), audio.getsampwidth(), audio.getnchannels()
            if not frames or len(audio.readframes(frames)) != frames * width * channels:
                raise ValueError("Truncated PCM clip")
            return frames / audio.getframerate()
    raise ValueError("Unsupported mounted audio format " + extension)


def _prepare(project, entry, existing):
    path = project.resolve(entry)
    if project.relative(path) != entry["source"]:
        raise ValueError("Source and GUID disagree for AudioClip " + entry["guid"])
    data = project.read(path)
    source_hash = project.dependencies[entry["source"]]
    suffix = path.suffix.lower()
    if suffix == ".wav":
        data = _wave_size(data)
    digest = sha256(data).hexdigest() if suffix == ".wav" else source_hash
    duration = _duration(data, suffix)
    basename = digest[:24] + suffix
    filename = next((prefix + basename for prefix in ("music-", "chime-")
                     if prefix + basename in existing), "clip-" + basename)
    info = {"asset": "assets:/" + filename, "seconds": duration, "name": entry["name"],
            "role": entry["role"], "source": entry["source"], "sourceSha256": source_hash,
            "sha256": digest, "bytes": len(data)}
    if filename in existing:
        target = existing[filename]
        if (target.is_symlink() or target.stat().st_size != len(data)
                or sha256(target.read_bytes()).hexdigest() != digest):
            raise ValueError("Conflicting local clip " + filename)
        data = None
    return entry["guid"], filename, info, data


def publish_audio(project, audio, output, *, workers=6):
    """Bound the in-flight buffers. Only the ordered consumer writes a new clip."""
    if type(workers) is not int or not 1 <= workers <= 16:
        raise ValueError("Expected 1..16 audio workers")
    seen = set()
    for entry in audio:
        if entry["guid"] in seen:
            raise ValueError("Duplicate audio GUID " + entry["guid"])
        seen.add(entry["guid"])
    existing = {p.name: p for p in output.iterdir() if p.suffix in (".ogg", ".wav")}
    result, digests = {}, {}
    todo, pending = iter(audio), deque()
    with ThreadPoolExecutor(max_workers=workers) as pool:
        def enqueue():
            entry = next(todo, None)
            if entry is not None:
                pending.append(pool.submit(_prepare, project, entry, existing))
        for _ in range(workers):
            enqueue()
        while pending:
            guid, name, info, data = pending.popleft().result()
            if name in digests:
                if digests[name] != info["sha256"]:
                    raise ValueError("Conflicting local clip " + name)
            elif data is not None:
                with (output / name).open("xb") as stream:
                    stream.write(data)
            digests[name] = info["sha256"]
            result[guid] = info
            del data
            enqueue()
    return result

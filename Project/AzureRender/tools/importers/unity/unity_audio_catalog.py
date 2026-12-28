"""Publish a GUID-keyed catalog of verified, local, relocatable audio assets."""
from __future__ import annotations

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


def publish_audio(project, audio, output):
    """Bind by GUID. Deduplicate equal bytes, even across previously mounted playlists."""
    result = {}
    by_digest = {}
    for entry in audio:
        guid = entry["guid"]
        if guid in result:
            raise ValueError("Duplicate audio GUID " + guid)
        path = project.resolve(entry)
        if project.relative(path) != entry["source"]:
            raise ValueError("Source and GUID disagree for AudioClip " + guid)
        data = project.read(path)
        suffix = path.suffix.lower()
        if suffix == ".wav":
            data = _wave_size(data)
        digest = sha256(data).hexdigest()
        if digest not in by_digest:
            duration = _duration(data, suffix)
            target = output / ("clip-" + digest[:24] + suffix)
            for prefix in ("music-", "chime-"):
                existing = output / (prefix + digest[:24] + suffix)
                if existing.is_file():
                    target = existing
                    break
            if target.exists():
                if target.is_symlink() or sha256(target.read_bytes()).hexdigest() != digest:
                    raise ValueError("Conflicting local clip " + target.name)
            else:
                target.write_bytes(data)
            by_digest[digest] = {"asset": "assets:/" + target.name, "seconds": duration}
        result[guid] = dict(by_digest[digest], name=entry["name"], role=entry["role"],
                            source=entry["source"], sourceSha256=project.dependencies[entry["source"]],
                            sha256=digest, bytes=len(data))
    return result

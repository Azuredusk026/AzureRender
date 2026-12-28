"""Bind an existing project playlist to one streaming audio source and its UGUI controls."""
from __future__ import annotations

import hashlib
import math
import re
import struct

from unity_source import component


def vorbis_seconds(data):
    """Read the sample rate and final granule of a single-stream Ogg Vorbis file."""
    head = data.find(b"\x01vorbis", 0, 4096)
    end = data.rfind(b"OggS")
    if (not data.startswith(b"OggS\x00") or head < 27 or head + 16 > end or end + 27 > len(data)
            or not data[end+5] & 4 or data[14:18] != data[end+14:end+18]):
        raise ValueError("Expected a single-stream Ogg Vorbis AudioClip")
    rate = struct.unpack_from("<I", data, head+12)[0]
    samples = struct.unpack_from("<q", data, end+6)[0]
    if not rate or samples <= 0:
        raise ValueError("Invalid AudioClip duration")
    return samples / rate


def _caption(text):
    """Strip the TextMeshPro size override, preserving the actual credit."""
    plain = re.sub(r"</?size(?:=[0-9.]+%?)?>", "", str(text), flags=re.IGNORECASE)
    return " ".join(plain.split())


def publish_clip(project, output, ref, prefix):
    path = project.resolve(ref)
    if path.suffix.lower() != ".ogg":
        raise ValueError("Expected Ogg Vorbis AudioClip")
    raw = project.read(path)
    seconds = vorbis_seconds(raw)
    digest = hashlib.sha256(raw).hexdigest()
    asset = prefix + "-" + digest[:24] + ".ogg"
    target = output / asset
    if not target.exists():
        target.write_bytes(raw)
    elif hashlib.sha256(target.read_bytes()).hexdigest() != digest:
        raise ValueError("Conflicting audio asset")
    return {"asset": "assets:/" + asset, "seconds": seconds}


def music_options(project, master, output, options):
    """Resolve the ordered, initially available subset of a local music catalog."""
    music = options.get("music")
    if not music:
        return options
    groups = [obj["data"][music["collection"]] for asset in master if asset["name"] == music["master"]
              for obj in asset["objects"] if music["collection"] in obj["data"]]
    if len(groups) != 1:
        raise ValueError("Expected exactly one music catalog")
    tracks, items = [], []
    page_size = int(music.get("pageSize", 6))
    if not 1 <= page_size <= 12:
        raise ValueError("Invalid playlist page size")
    for entry in groups[0]:
        if str(entry.get("IsManualUnlock", 0)) not in ("0", "False"):
            continue
        clip = publish_clip(project, output, entry["AudioClip"], "music")
        title, credit = _caption(entry["Title"]), _caption(entry["Credit"])
        tracks.append({"title": title, "artist": credit, **clip})
        items.append({"id": "track-" + str(len(tracks)), "label": title,
                      "op": "track", "value": len(tracks), "hidden": len(tracks) > page_size})
    if not tracks or len(tracks) > 256:
        raise ValueError("Expected 1..256 available playlist rows")
    if len(tracks) > page_size:
        for val, caption in ((-1, {"zh-Hans": "上一页", "en": "Previous page"}),
                             (1, {"zh-Hans": "下一页", "en": "Next page"})):
            items.append({"id": "page-back" if val < 0 else "page-next", "label": caption,
                          "op": "page", "value": val})
    menu = {"source": music["source"], "trigger": music["trigger"], "title": music["heading"], "items": items}
    text = {**options.get("initialText", {}), music["title"]: tracks[0]["title"],
            music["artist"]: tracks[0]["artist"]}
    return dict(options, tracks=tracks, initialText=text, menus=[*options.get("menus", []), menu])


def mount_music(nodes, options):
    if not options or not options.get("tracks"):
        return
    mount_source(nodes, "unity-playlist", "Music", "unityPlaylist", options["tracks"][0]["asset"],
                 options["music"].get("volume", .25))


def mount_source(nodes, node_id, title, marker, asset, volume):
    volume = float(volume)
    if not math.isfinite(volume) or not 0 <= volume <= 1:
        raise ValueError("Invalid audio volume")
    node = next((row for row in nodes if row["id"] == node_id), None)
    if node is None:
        node = {"id": node_id, "name": title, marker: True, "components": {
            "azure.transform": component("azure.transform", {
                "translation": [0., 0., 0.], "rotation": [0., 0., 0.], "scale": [1., 1., 1.]})}}
        nodes.append(node)
    elif not node.get(marker):
        raise ValueError("Audio node id occupied")
    data = {"asset": asset, "volume": volume, "enabled": True,
            "loop": False, "autoplay": False, "gainFadeMs": 25}
    node["components"]["azure.audio-source"] = component("azure.audio-source", data)


def music_sprites(canvas):
    """Extract play/pause/loop images from the authored controller."""
    music = canvas.options.get("music")
    if not music:
        return {}
    parts = canvas.parts(music["controller"])
    result = {}
    for name, field in music["icons"].items():
        refs = [part.data[field] for part in parts if field in part.data]
        if len(refs) != 1:
            raise ValueError("Unbound playlist image field " + field)
        src = canvas.resolver(refs[0])
        if not src:
            raise ValueError("Missing playlist icon " + name)
        result[name] = src
    return result


def bind_music(canvas, view, ids, buttons, require):
    music = canvas.options.get("music")
    if not music:
        return
    player = {k: require(music[k], buttons) for k in ("play", "previous", "next", "mute", "shuffle", "loop")}
    player.update({k: require(music[k], ids) for k in ("title", "artist", "progress")})
    player.update(node="unity-playlist", tracks=canvas.options["tracks"], failure=music["failure"],
                  pageSize=int(music.get("pageSize", 6)), volume=float(music.get("volume", .25)),
                  icons={k: "assets:/" + v for k, v in canvas.music_icons.items()})
    view["music"] = player
    fill = "#" + player["progress"]
    if music.get("rail"):
        rail = require(music["rail"], ids)
        canvas.css.append(f"#{rail}{{background-color:#d7d8f450;border-radius:0.12vw;}}")
    canvas.css.extend([f'{fill}{{top:0;height:100%;width:0%;}}',
                       f'#{player["title"]},#{player["artist"]}{{overflow:hidden;text-overflow:ellipsis;}}'])
    for n in range(1, 101):
        canvas.css.append(f"{fill}.progress-{n}{{width:{n}%;}}")

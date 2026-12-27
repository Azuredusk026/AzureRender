"""把通用导入器的线性环境及 sRGB 全景编码为 AZOA0001。"""
from __future__ import annotations

import io
import pathlib
import struct

import numpy as np
from PIL import Image


_ENV = struct.Struct("<8s3I")
_ARRAY = struct.Struct("<8s4I4f2I")
_MAX_BYTES = 256 << 20
_MAX_PIXELS = 16 << 20
_MIN_SIDE = 16
_BLOCK_PIXELS = 65536
_HDR_ERROR = "HDR/EXR requires a linear decoder or conversion to AZENV001"


def _check_srgb(image, stream, header):
    # unity_reflections 把线性全景写成 AZENV001。保留原扩展名的全景
    # 已由导入器声明为 sRGB，原始字节可以没有内嵌色彩标签。
    if image.format == "PNG" and header[24] > 8:
        raise ValueError("sRGB PNG conversion supports at most 8 bits per channel")
    info = image.info
    exif = image.getexif()
    if (image.mode not in ("RGB", "RGBA", "L", "LA", "P", "1")
            or getattr(image, "n_frames", 1) != 1 or exif.get(274, 1) != 1):
        raise ValueError("expected a single top-left RGB or grayscale panorama")
    color = exif.get_ifd(0x8769).get(0xA001, 1) if 0x8769 in exif else exif.get(0xA001, 1)
    if (color != 1 or "icc_profile" in info or abs(info.get("gamma", .45455) - .45455) > .001
            or ("chromaticity" in info and not np.allclose(
                info["chromaticity"], (.3127, .329, .64, .33, .3, .6, .15, .06), atol=.0001))):
        raise ValueError("expected unambiguous sRGB metadata")
    if image.format == "PNG":
        # 部分 Pillow 版本忽略 cICP。按块长度跳过元数据，保留解码位置。
        pos = stream.tell()
        stream.seek(8)
        while True:
            size, chunk = struct.unpack(">I4s", stream.read(8))
            if chunk == b"cICP":
                raise ValueError("unsupported PNG cICP color metadata")
            if chunk == b"IDAT":
                break
            stream.seek(size + 4, 1)
        stream.seek(pos)


def _source(path, *, decode):
    """预检时仅返回建议边长。解码时返回本层独占的线性 RGB。"""
    try:
        suffix = path.suffix.lower()
        if suffix in (".hdr", ".exr"):
            raise ValueError(_HDR_ERROR)
        with path.open("rb") as stream:
            length = stream.seek(0, 2)
            stream.seek(0)
            header = stream.read(25)
            if header.startswith((b"#?RADIANCE", b"#?RGBE", b"\x76\x2f\x31\x01")):
                raise ValueError(_HDR_ERROR)
            if header.startswith(b"AZENV"):
                magic, w, h, levels = _ENV.unpack_from(header)
                cube = magic == b"AZENV002"
                faces = 6 if cube else 1
                if magic not in (b"AZENV001", b"AZENV002") or levels != 1:
                    raise ValueError("expected single-level AZENV001 or AZENV002")
                if not (0 < w <= 8192 and w == (h if cube else 2*h) and w*h*faces <= _MAX_PIXELS):
                    raise ValueError("invalid or oversized AZENV projection")
                if length != _ENV.size + faces*w*h*8:
                    raise ValueError("AZENV payload length differs")
                if not decode:
                    return 2*w if cube else h
                stream.seek(_ENV.size)
                rgba = np.frombuffer(stream.read(length - _ENV.size), dtype="<f2").reshape(faces, h, w, 4)
                if not np.isfinite(rgba).all():
                    raise ValueError("nonfinite AZENV texel")
                rgb = np.maximum(rgba[..., :3], 0)
                return _pad_cube(rgb) if cube else rgb[0]

            if suffix not in (".png", ".jpg", ".jpeg") or not 0 < length <= 64 << 20:
                raise ValueError("expected AZENV or sRGB PNG/JPEG up to 64 MiB")
            stream.seek(0)
            with Image.open(stream, formats=("PNG", "JPEG")) as image:
                w, h = image.size
                if not (0 < w <= 8192 and w == 2*h and w*h <= _MAX_PIXELS):
                    raise ValueError("expected a bounded 2:1 panorama")
                if not decode:
                    return h
                _check_srgb(image, stream, header)
                t = np.arange(256, dtype=np.float32) / 255
                linear = np.where(t <= .04045, t / 12.92, ((t + .055) / 1.055)**2.4)
                return linear[np.asarray(image.convert("RGB"))]
    except (OSError, ValueError, SyntaxError, struct.error, Image.DecompressionBombError) as exc:
        raise ValueError(f"{path}: {exc}") from exc


def _cube_uv(x, y, z):
    """EnvironmentAsset 的 +X、-X、+Y、-Y、+Z、-Z 面，原点在左上。"""
    major = np.maximum(np.maximum(abs(x), abs(y)), abs(z))
    on_x = abs(x) == major
    on_y = (abs(y) == major) & ~on_x
    face = np.where(on_x, np.where(x < 0, 1, 0),
                    np.where(on_y, np.where(y < 0, 3, 2), np.where(z < 0, 5, 4)))
    u = np.where(on_x, np.where(x < 0, z, -z), np.where(on_y | (z >= 0), x, -x))
    v = np.where(on_y, np.where(y < 0, -z, z), -y)
    return face, u / major, v / major


def _pad_cube(faces):
    # 单纹素面扩为常色块，保留轴向颜色。边框从相邻面取样，角点共享三个面。
    if faces.shape[1] == 1:
        faces = np.broadcast_to(faces, (6, 2, 2, faces.shape[-1]))
    n = faces.shape[1]
    padded = np.pad(faces, ((0, 0), (1, 1), (1, 1), (0, 0)))
    t = np.arange(1, n+1)
    lo, hi = np.zeros_like(t), np.full_like(t, n+1)
    i, j = np.r_[t, t, lo, hi], np.r_[lo, hi, t, t]
    u, v = (i-.5)*(2/n)-1, (j-.5)*(2/n)-1
    one = np.ones_like(u)
    directions = ((one, -v, -u), (-one, -v, u), (u, one, v), (u, -one, -v),
                  (u, -v, one), (-u, -v, -one))
    for dst, direction in zip(padded, directions):
        face, s, t = _cube_uv(*direction)
        dst[j, i] = faces[face, ((t+1)*(n/2)).astype(int), ((s+1)*(n/2)).astype(int)]
        for a, b in ((0, 1), (-1, -2)):
            for c, d in ((0, 1), (-1, -2)):
                dst[a, c] = np.mean([dst[b, c], dst[a, d], dst[b, d]], axis=0, dtype=np.float32)
    return padded


def _sample(pixels, x, y, z):
    cube = pixels.ndim == 4
    if cube:
        face, u, v = _cube_uv(x, y, z)
        scale = (pixels.shape[1] - 2) * .5
        sx, sy = (u+1)*scale + .5, (v+1)*scale + .5
    else:
        h, w = pixels.shape[:2]
        sx = (np.arctan2(z, x) / (2*np.pi) + .5)*w - .5
        sy = np.clip(np.arccos(np.clip(y, -1, 1)) / np.pi*h - .5, 0, h-1)
    i, j = np.floor(sx).astype(np.int32), np.floor(sy).astype(np.int32)
    a = (sx - i).astype(np.float32)[..., None]
    b = (sy - j).astype(np.float32)[..., None]

    def at(ix, iy):
        rgb = pixels[face, iy, ix] if cube else pixels[iy, ix % w]
        return rgb.astype(np.float32, copy=False)

    k = j+1 if cube else np.minimum(j+1, h-1)
    top, bottom = at(i, j), at(i, k)
    top += a * (at(i+1, j) - top)
    bottom += a * (at(i+1, k) - bottom)
    return top + b * (bottom - top)


def project_cube_panorama(faces, target):
    """按全局环境的像素中心和经度方向重采样线性六面图，跨面插值沿用反射探针规则。"""
    if (target.ndim != 3 or faces.ndim != 4 or not target.shape[0] or not faces.shape[1] or
            target.shape[1] != 2*target.shape[0] or faces.shape[0] != 6 or
            faces.shape[1] != faces.shape[2] or faces.shape[3] != target.shape[2]):
        raise ValueError("Expected six square faces and a 2:1 panorama")
    h, w = target.shape[:2]
    cube = _pad_cube(faces)
    phi = ((np.arange(w) + .5)/w - .5) * (2*np.pi)
    x, z = np.cos(phi), np.sin(phi)
    rows = max(1, _BLOCK_PIXELS // w)
    for begin in range(0, h, rows):
        end = min(h, begin + rows)
        theta = (np.arange(begin, end)[:, None] + .5) * (np.pi/h)
        ring = np.sin(theta)
        target[begin:end] = _sample(cube, ring*x, np.cos(theta), ring*z)


def _prepare_radiance(pixels, width):
    """由每个源纹素的立体角计算球面平均值，并对极区作经度预滤波。"""
    if pixels.ndim == 4:
        faces = pixels[:, 1:-1, 1:-1]
        t = np.linspace(-1, 1, faces.shape[1]+1)
        x, y = t[None, :], t[:, None]
        integral = np.arctan2(x*y, np.sqrt(1+x*x+y*y))
        area = np.diff(np.diff(integral, axis=0), axis=1)
        return np.einsum("ij,fijc->c", area, faces, dtype=np.float64) / (4*np.pi)

    h, w = pixels.shape[:2]
    bands = -np.diff(np.cos(np.linspace(0, np.pi, h+1)))
    mean = np.einsum("i,ijc->c", bands, pixels, dtype=np.float64) / (2*w)
    # 纬圈周长正比于 sin(theta)。周期滑窗覆盖子采样之间可能错过的经线。
    for row in range(h//2):
        radius = int(h / (width * np.sin((row+.5)*np.pi/h)))
        if not radius:
            break
        rows = [row, h-1-row]
        padded = np.pad(pixels[rows], ((0, 0), (radius+1, radius), (0, 0)), mode="wrap")
        sums = padded.cumsum(axis=1, dtype=np.float64)
        span = 2*radius+1
        pixels[rows] = (sums[:, span:] - sums[:, :-span]) / span
    return mean


def _project(pixels, side, steps):
    # 反解 octahedral_environment.glsl。径向投影的立体角权重正比于 |p|^-3。
    # 按行分块，预算降采样时在目标纹素内积分，避免整幅高分辨率方向缓冲。
    rgb = np.empty((side, side, 3), np.float32)
    area = np.empty((side, side), np.float32)
    width = side * steps
    mean = _prepare_radiance(pixels, width)
    axis = (np.arange(width, dtype=np.float32) + .5)*(2/width) - 1
    rows = max(1, _BLOCK_PIXELS // (width * steps))
    u = axis[None, :]
    for first in range(0, side, rows):
        last = min(side, first + rows)
        v = axis[first*steps:last*steps, None]
        z = 1 - abs(u) - abs(v)
        fold = np.minimum(z, 0)
        x = u + np.where(u < 0, -fold, fold)
        y = v + np.where(v < 0, -fold, fold)
        inv = 1 / np.sqrt(x*x + y*y + z*z)
        color = _sample(pixels, x*inv, y*inv, z*inv)
        weight = inv**3
        if steps > 1:
            color, weight = _reduce(color, weight, steps)
        rgb[first:last], area[first:last] = color, weight
    # 减少离散积分误差。校正在线性空间完成，零能量通道保持为零。
    flux = np.einsum("ij,ijc->c", area, rgb, dtype=np.float64)
    scale = np.divide(mean * area.sum(dtype=np.float64), flux, out=np.ones(3), where=flux > 0)
    rgb *= scale.astype(np.float32)
    return rgb, area


def _reduce(rgb, area, factor):
    h, w = area.shape
    shape = (h//factor, factor, w//factor, factor)
    weights = area.reshape(shape).sum(axis=(1, 3), dtype=np.float64)
    flux = np.multiply(rgb, area[..., None], dtype=np.float64).reshape(*shape, 3).sum(axis=(1, 3))
    return (flux / weights[..., None]).astype(np.float32), weights.astype(np.float32)


def _pack(rgb):
    # VK_FORMAT_B10G11R11_UFLOAT_PACK32。直接从 float32 舍入到最近偶数，
    # 次正规数沿用最小指数。进位至保留指数时饱和到最大有限数。
    word = np.zeros(rgb.shape[:2], dtype=np.uint32)
    for channel, bits, shift in ((0, 6, 0), (1, 6, 11), (2, 5, 22)):
        value = rgb[..., channel]
        exponent = np.frexp(np.maximum(value, 2**-14))[1] - 1
        units = np.rint(np.ldexp(value, bits - exponent)).astype(np.uint32)
        code = ((exponent + 14).astype(np.uint32) << bits) + units
        word |= np.minimum(code, (31 << bits) - 1) << shift
    return word.astype("<u4", copy=False)


def _layout(preferred, layers):
    side = min(4096, 1 << (max(_MIN_SIDE, preferred) - 1).bit_length())
    while side >= _MIN_SIDE:
        texels = sum((side >> mip)**2 for mip in range(side.bit_length()))
        if _ARRAY.size + 4*layers*texels <= _MAX_BYTES:
            return side
        side //= 2
    raise ValueError("octahedral array exceeds 256 MiB")


def _write_levels(output, path, indices, layers, side, steps):
    rgb, area = _project(_source(path, decode=True), side, steps)
    offset = _ARRAY.size
    while True:
        # clamp-to-edge 下，折边两侧是同一条边上顺序相反的纹素。
        for edge in (rgb[0], rgb[-1], rgb[:, 0], rgb[:, -1]):
            edge[:] = (edge + edge[::-1]) * .5
        side = len(rgb)
        stride = 4 * side**2
        rows = max(2, _BLOCK_PIXELS // side)
        if side > 1:
            next_rgb = np.empty((side//2, side//2, 3), np.float32)
            next_area = np.empty((side//2, side//2), np.float32)
        for first in range(0, side, rows):
            block = rgb[first:first+rows]
            words = _pack(block)
            for layer in indices:
                output.seek(offset + layer*stride + first*side*4)
                output.write(words)
            if side > 1:
                dst = slice(first//2, (first+rows)//2)
                next_rgb[dst], next_area[dst] = _reduce(block, area[first:first+rows], 2)
        if side == 1:
            return
        offset += layers*stride
        rgb, area = next_rgb, next_area


def encode_octahedral(sources: list[pathlib.Path]) -> bytes:
    """按输入顺序编码 1 至 33 层，共用 16 至 4096 的二次幂边长。

    接受单级 AZENV002 六面图、AZENV001 全景和导入器声明为 sRGB 的
    2:1 PNG/JPEG。位图每通道至多 8 位，文件至多 64 MiB。
    每层至多 16 × 1024² 个源纹素。负值归零，超范围值饱和到有限上限。
    目标边长取最大面宽的两倍或全景高度，向上取整后按 256 MiB 总预算缩小。
    返回完整 mip 链。来源或格式无效时抛出 ValueError。
    """
    layers = len(sources)
    if not 1 <= layers <= 33:
        raise ValueError("expected 1..33 environment layers")
    # 同一环境可被多个探针引用。每个路径只投影一次，各层保留输入序号。
    indices = {}
    for layer, path in enumerate(sources):
        indices.setdefault(path, []).append(layer)
    sizes = {path: _source(path, decode=False) for path in indices}
    side = _layout(max(sizes.values()), layers)
    levels = side.bit_length()
    output = io.BytesIO()
    output.write(_ARRAY.pack(b"AZOA0001", side, side, layers, levels, 1, 1, 0, 0, 1, 1))
    for path, size in sizes.items():
        steps = (2*size + side - 1)//side
        _write_levels(output, path, indices[path], layers, side, steps)
    return output.getvalue()

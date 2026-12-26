"""用内存中的数学纹素复核 AZOA0001 和着色器的采样约定。"""
import io
import math
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
import zlib

import numpy as np
from PIL import Image, PngImagePlugin

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
import unity_octahedral as octa


def native(rgb, alpha=1):
    cube = rgb.ndim == 4
    height, width = rgb.shape[-3:-1]
    rgba = np.empty((*rgb.shape[:-1], 4), dtype="<f2")
    rgba[..., :3], rgba[..., 3] = rgb, alpha
    return struct.pack("<8sIII", b"AZENV002" if cube else b"AZENV001", width, height, 1) + rgba.tobytes()


def bitmap(pixels, fmt="PNG", **kwargs):
    stream = io.BytesIO()
    Image.fromarray(np.asarray(pixels, dtype=np.uint8)).save(stream, fmt, **kwargs)
    return stream.getvalue()


def encode(*entries):
    files = {Path(f"layer-{i}.{ext}"): raw for i, (ext, raw) in enumerate(entries)}

    def read(path, mode="r"):
        assert mode == "rb"
        return io.BytesIO(files[path])

    with patch.object(Path, "open", read):
        return octa.encode_octahedral(list(files))


def unpack(data):
    magic, side, height, layers, levels, *metadata = struct.unpack_from("<8s4I4f2I", data)
    assert magic == b"AZOA0001" and side == height and 1 <= side <= 4096
    assert metadata == [1, 1, 0, 0, 1, 1] and levels == side.bit_length()
    words = np.frombuffer(data, dtype="<u4", offset=48)
    # R11/G11/B10 的指数与 half 相同，补足尾数即可独立检查量化结果。
    rgb = np.stack([(((words >> shift) & mask) << pad).astype("<u2").view("<f2")
                    for shift, mask, pad in ((0, 2047, 4), (11, 2047, 4), (22, 1023, 5))], -1)
    assert np.isfinite(rgb).all()
    offset, result = 0, []
    for mip in range(levels):
        n = side >> mip
        end = offset + n * n * layers
        result.append(rgb[offset:end].astype(np.float32).reshape(layers, n, n, 3))
        offset = end
    assert offset == len(words)
    return result


def sample(image, direction):
    # OctahedralEnvironment::directionUv + clamp-to-edge 双线性采样。
    x, y, z = np.asarray(direction, float) / np.abs(direction).sum()
    if z < 0:
        x, y = (1 - abs(y)) * (-1 if x < 0 else 1), (1 - abs(x)) * (-1 if y < 0 else 1)
    u, v = np.clip((np.array([x, y]) + 1) * (len(image) / 2) - .5, 0, len(image) - 1)
    i, j = int(u), int(v)
    p, q = min(i + 1, len(image) - 1), min(j + 1, len(image) - 1)
    a, b = u - i, v - j
    return ((1-a)*image[j, i] + a*image[j, p])*(1-b) + ((1-a)*image[q, i] + a*image[q, p])*b


def cube_directions(side):
    u, v = np.meshgrid((np.arange(side) + .5) * (2/side) - 1, (np.arange(side) + .5) * (2/side) - 1)
    one = np.ones_like(u)
    faces = np.array([(one, -v, -u), (-one, -v, u), (u, one, v), (u, -one, -v),
                      (u, -v, one), (-u, -v, -one)]).transpose(0, 2, 3, 1)
    return faces / np.linalg.norm(faces, axis=-1, keepdims=True)


def panorama_directions(height):
    phi, theta = np.meshgrid(((np.arange(2*height) + .5)/height - 1)*math.pi,
                             (np.arange(height) + .5)/height*math.pi)
    return np.stack([np.sin(theta)*np.cos(phi), np.cos(theta), np.sin(theta)*np.sin(phi)], -1)


class OctahedralTests(unittest.TestCase):
    def test_six_axes_single_texel_faces(self):
        colors = np.array([[4, 0, 0], [0, 4, 0], [0, 0, 4], [1, 2, 3], [4, 4, 0], [2, 0, 2]])
        levels = unpack(encode(("azenv", native(colors[:, None, None, :]))))
        axes = np.repeat(np.eye(3), 2, axis=0) * np.tile([[1], [-1]], (3, 1))
        for axis, color in zip(axes, colors):
            with self.subTest(axis=axis.tolist()):
                np.testing.assert_allclose(sample(levels[0][0], axis), color, atol=.04)
        np.testing.assert_allclose(levels[-1][0, 0, 0], colors.mean(0), rtol=.02)

    def test_mixed_sizes_direction_basis_and_edges(self):
        entries = [("azenv", native(1 + cube_directions(9))),
                   ("azenv", native(1 + panorama_directions(32)))]
        levels = unpack(encode(*entries))
        for layer in levels[0]:
            for d in np.concatenate([np.eye(3), -np.eye(3), cube_directions(3).reshape(-1, 3)]):
                np.testing.assert_allclose(sample(layer, d), 1+d, atol=.055)
            for d in ((-1, .1, 0), (.4, 0, -1), (0, .4, -1), (1, 1, 0), (-1, -1, -1)):
                unit = d / np.linalg.norm(d)
                np.testing.assert_allclose(sample(layer, unit), 1+unit, atol=.055)
        for level in levels:
            np.testing.assert_array_equal(level[:, 0], level[:, 0, ::-1])
            np.testing.assert_array_equal(level[:, -1], level[:, -1, ::-1])
            np.testing.assert_array_equal(level[:, :, 0], level[:, ::-1, 0])
            np.testing.assert_array_equal(level[:, :, -1], level[:, ::-1, -1])
        np.testing.assert_allclose(levels[-1], 1, atol=.02)

    def test_order_color_space_alpha_and_mips(self):
        info = PngImagePlugin.PngInfo()
        info.add(b"sRGB", b"\0")
        png = bitmap([[[10, 128, 255, 0]]*2], pnginfo=info)
        jpg = bitmap(np.full((2, 4, 3), 128), "JPEG")
        linear = native(np.full((3, 6, 3), .5), alpha=0)
        cube = native(np.broadcast_to([.125, 2, 32], (6, 2, 2, 3)))
        entries = [("png", png), ("azenv", linear), ("JPEG", jpg), ("azenv", cube), ("png", png)]
        data = encode(*entries)
        self.assertIs(type(data), bytes)
        self.assertEqual(data, encode(*entries))
        gray = ((128/255 + .055)/1.055)**2.4
        expected = np.array([[10/255/12.92, gray, 1], [.5]*3, [gray]*3, [.125, 2, 32], [10/255/12.92, gray, 1]])
        for mip in unpack(data):
            np.testing.assert_allclose(mip, np.broadcast_to(expected[:, None, None], mip.shape), rtol=.012)

    def test_panorama_wrap_and_linear_interpolation(self):
        # -X 落在经度首尾的正中。先解码再插值，红蓝各占一半。
        raw = bitmap([[[255, 0, 0], [0, 0, 255]]])
        image = unpack(encode(("png", raw)))[0][0]
        np.testing.assert_allclose(sample(image, (-1, 0, 0)), [.5, 0, .5], atol=.01)

    def test_solid_angle_of_small_bright_texels(self):
        # 正方形角落 [3/4, 1]² 的立体角由四个顶点计算。全景首行按纬带面积计算。
        cube = np.zeros((6, 8, 8, 3))
        cube[0, 0, 0, 0] = 1024
        panorama = np.zeros((32, 64, 3))
        panorama[0, 8, 1] = panorama[-1, -1, 2] = 1024

        def primitive(x, y):
            return math.atan2(x*y, math.sqrt(1 + x*x + y*y))

        corner = (primitive(1, 1) - 2*primitive(.75, 1) + primitive(.75, .75)) / (4*math.pi)
        pole = (1 - math.cos(math.pi/32)) / 128
        for source, expected in [(cube, [corner, 0, 0]), (panorama, [0, pole, pole])]:
            levels = unpack(encode(("azenv", native(source))))
            np.testing.assert_allclose(levels[-1][0, 0, 0], np.array(expected)*1024, rtol=.016)
            np.testing.assert_array_equal((levels[0] > 0).any(axis=(0, 1, 2)), np.array(expected) > 0)

    def test_cube_neighbor_filter(self):
        # 以每对相邻面的两侧逼近同一条边，排除面内 clamp 引起的跳变。
        faces = octa._pad_cube((1 + cube_directions(4)).astype(np.float32))
        for i, j in ((0, 1), (0, 2), (1, 2)):
            for a, b in ((1, 1), (-1, 1), (1, -1), (-1, -1)):
                directions = np.full((2, 3), .37)
                directions[:, i], directions[:, j] = a, b
                directions[0, i] *= 1.00001
                directions[1, j] *= 1.00001
                pair = octa._sample(faces, *directions.T)
                np.testing.assert_allclose(pair[0], pair[1], atol=.0001)

    def test_packed_extrema_and_rounding(self):
        values = [[-1, 65504, 65504], [2**-20, 2**-21, 2**-19], [1+1/128, 1+3/128, 1+3/64]]
        entries = [("azenv", native(np.tile(color, (1, 2, 1)))) for color in values]
        for mip in unpack(encode(*entries)):
            np.testing.assert_array_equal(mip[:, 0, 0], [[0, 65024, 64512], [2**-20, 0, 2**-19],
                                                         [1, 1+2/64, 1+2/32]])

    def test_all_nonnegative_finite_half_codes(self):
        # 独立构造相邻可表示数的中点表，覆盖零、次正规数、进位与饱和。
        half = np.arange(0x7c00, dtype=np.uint16).view(np.float16).astype(np.float32)
        words = octa._pack(np.broadcast_to(half[None, :, None], (1, len(half), 3)))[0]
        for bits, shift in ((6, 0), (6, 11), (5, 22)):
            table = half[::1 << (10-bits)]
            mid = (table[1:] + table[:-1]) * .5
            lower = np.searchsorted(mid, half)
            upper = np.searchsorted(mid, half, side="right")
            expected = np.where(lower % 2, upper, lower)
            np.testing.assert_array_equal((words >> shift) & ((1 << (bits+5))-1), expected)

    def test_repeated_sources_and_blocks_preserve_order(self):
        first, second = Path("first.azenv"), Path("second.azenv")
        a = native(1 + panorama_directions(24))
        b = native(1 + cube_directions(9))
        expected = encode(("azenv", a), ("azenv", b), ("azenv", a))
        files = {first: a, second: b}
        with patch.object(Path, "open", lambda path, mode: io.BytesIO(files[path])), \
                patch.object(octa, "_BLOCK_PIXELS", 128), \
                patch.object(octa, "_project", wraps=octa._project) as project:
            self.assertEqual(octa.encode_octahedral([first, second, first]), expected)
            self.assertEqual(project.call_count, 2)

    def test_limits(self):
        item = ("azenv", native(np.ones((1, 2, 3))))
        self.assertEqual(unpack(encode(*([item]*33)))[0].shape[0], 33)
        for count in (0, 34):
            with self.assertRaisesRegex(ValueError, "33"):
                encode(*([item]*count))

    def test_budget_includes_header_and_all_levels(self):
        # 三层 4096² 全链的纹素恰好比 256 MiB 少 4 字节，加入文件头后必须缩小。
        for count, expected in ((2, 4096), (3, 2048), (12, 1024), (33, 1024)):
            self.assertEqual(octa._layout(4096, count), expected)
        limit = 48 + 2*4*(16**2 + 8**2 + 4**2 + 2**2 + 1)
        entries = [("azenv", native(np.ones((32, 64, 3)))), ("azenv", native(np.full((6, 1, 1, 3), 4)))]
        with patch.object(octa, "_MAX_BYTES", limit):
            data = encode(*entries)
            self.assertEqual(len(data), limit)
            for level in unpack(data):
                np.testing.assert_array_equal(level[0], 1)
                np.testing.assert_array_equal(level[1], 4)
        with patch.object(octa, "_MAX_BYTES", limit-1), self.assertRaisesRegex(ValueError, "256 MiB"):
            encode(*entries)

    def test_invalid_native(self):
        good = native(np.ones((1, 2, 3)))
        invalid = [good[:8], good[:-1], good+b"\0", b"AZENV003"+good[8:],
                   good[:16]+struct.pack("<I", 2)+good[20:]+bytes(8),
                   native(np.ones((6, 1, 2, 3))), native(np.ones((1, 1, 3))),
                   native(np.ones((1, 2, 3)), alpha=math.nan),
                   native(np.full((6, 1, 1, 3), math.inf))]
        for w, h, mips in [(0, 0, 1), (2, 1, 0), (2, 1, 3), (2**31, 2**30, 1)]:
            invalid.append(struct.pack("<8sIII", b"AZENV001", w, h, mips))
        for index, raw in enumerate(invalid):
            with self.subTest(index=index), self.assertRaisesRegex(ValueError, "layer-1"):
                encode(("azenv", good), ("azenv", raw))

    def test_bitmap_precision_and_metadata(self):
        high = io.BytesIO()
        Image.fromarray(np.ones((1, 2), dtype=np.uint16)).save(high, "PNG")
        with self.assertRaisesRegex(ValueError, "8 bits"):
            encode(("png", high.getvalue()))
        pixels = np.zeros((1, 2, 3))
        raw = bitmap(pixels)
        chunk = b"cICP" + bytes([9, 16, 0, 1])
        wide = raw[:33] + struct.pack(">I", 4) + chunk + struct.pack(">I", zlib.crc32(chunk)) + raw[33:]
        with self.assertRaisesRegex(ValueError, "cICP"):
            encode(("png", wide))
        exif = Image.Exif()
        exif[0x8769] = {0xA001: 65535}
        with self.assertRaisesRegex(ValueError, "sRGB"):
            encode(("jpg", bitmap(pixels, "JPEG", exif=exif)))

    def test_invalid_bitmap_and_unsupported_hdr(self):
        info = PngImagePlugin.PngInfo()
        info.add(b"gAMA", struct.pack(">I", 100000))
        exif = Image.Exif()
        exif[274] = 6
        pixels = np.zeros((1, 2, 3))
        for ext, raw in [("jpg", b"invalid"), ("png", bitmap(np.zeros((1, 1, 3)))),
                         ("png", bitmap(pixels, pnginfo=info)), ("jpg", bitmap(pixels, "JPEG", exif=exif)),
                         ("png", bitmap(pixels, icc_profile=b"unknown"))]:
            with self.subTest(ext=ext), self.assertRaisesRegex(ValueError, "layer-0"):
                encode((ext, raw))
        for ext, raw in [("hdr", b"#?RADIANCE\n\n-Y 1 +X 2\n"), ("EXR", b"\x76\x2f\x31\x01"),
                         ("png", b"#?RGBE\n\n-Y 1 +X 2\n")]:
            with self.subTest(ext=ext), self.assertRaisesRegex(ValueError, "HDR|EXR"):
                encode((ext, raw))


if __name__ == "__main__":
    unittest.main()

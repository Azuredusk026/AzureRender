"""Exercise the diffuse texture reuse predicate through the public Vulkan compute fixture."""
import itertools
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def verify(compiler, host):
    tests = Path(__file__).resolve().parent
    directions = [(1, .23, .7), (-1, .1, 0.), (-1, .1, -0.), (-1, .1, 1e-7),
                  (-1, .1, -1e-7), (0., 1, .2), (-0., 1, .2)]
    queries = list(itertools.product(directions, (0., -0., 1e-6, .7), (0., .5, 1.), (0., .375, 1.)))
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        shader = root / "test.spv"
        subprocess.run([compiler, "--target-env=vulkan1.1", "-I" + str(tests.parent / "shaders"),
                        tests / "shaders/diffuse_environment_reuse_test.comp", "-o", shader], check=True)
        # The last level of this partial mip chain varies across the longitude seam.
        texels = []
        for mip, side in enumerate((8, 4)):
            for y, x in itertools.product(range(side), repeat=2):
                red = (15 << 6) | ((x * 7 + y * 5 + mip) % 64)
                green = (16 << 6) | ((x + 3 * y) % 64)
                blue = (17 << 5) | ((3 * x + y) % 32)
                texels.append(red | (green << 11) | (blue << 22))
        asset = root / "environment.azoa"
        header = struct.pack("<8s4I4f2I", b"AZOA0001", 8, 8, 1, 2, 1, 1, 0, 0, 1, 1)
        asset.write_bytes(header + struct.pack(f"<{len(texels)}I", *texels))
        inputs = root / "queries.txt"
        inputs.write_text("".join(" ".join(map(str, (*direction, mip, 0, angle, strength, 1))) + "\n"
                                  for direction, angle, mip, strength in queries))
        result = subprocess.run([host, shader, asset, inputs], check=True, stdout=subprocess.PIPE, text=True)
    rows = [list(map(float, line.split())) for line in result.stdout.splitlines()]
    if len(rows) != len(queries) or any(len(r) != 8 or r[3] != 1 for r in rows):
        raise ValueError("Diffuse texture sample or weighted response differs from the reference")
    if any(r[6] for q, r in zip(queries, rows) if q[1] != 0):
        raise ValueError("Rotated inputs must execute their own texture read")
    if not any(r[6] for r in rows) or not any(r[7] for r in rows):
        raise ValueError("The fixture must exercise reuse and spatially distinct reads")
    print(f"{len(rows)} exact queries, {sum(int(r[6]) for r in rows)} reused texture reads")


if __name__ == "__main__":
    verify(*sys.argv[1:])

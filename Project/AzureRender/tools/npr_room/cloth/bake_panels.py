"""Project native panel contacts onto existing glTF shape tracks."""

import argparse
import io
import hashlib
import json
from pathlib import Path
import subprocess
import time
import numpy as np
from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.verify_room_seated_actions import matrix, reconstruct
from tools.npr_room.room_seat_contact import Skin, add_values, crossing_mask
from tools.npr_room.verify_room_sleeve import CONFIG, sleeve_mask
from tools.npr_room.garment_orientation import orientation


def vertices(skin, node):
    if node["morphs"]:
        return reconstruct(skin, node)
    world = np.tile(np.eye(4), (len(skin.doc["nodes"]), 1, 1))
    for joint in node["joints"]:
        world[joint["index"]] = matrix(joint["world"])
    return skin.vertices(world)


def bounded_tracks(coeff, limit):
    """Scale a whole displacement track together before contact validation."""
    if not np.isfinite(limit) or limit <= 0 or not np.isfinite(coeff).all():
        raise ValueError("Invalid displacement envelope")
    peak = np.linalg.norm(coeff, axis=2).max(axis=0)
    scale = np.ones_like(peak)
    excess = peak > limit
    # Reserve one float32 rounding margin for the glTF output.
    scale[excess] = (limit * (1.0 - np.finfo(np.float32).eps)) / peak[excess]
    return coeff * scale[None, :, None]


def seam_neighbours(skin, seeds):
    """Return all faces incident to a seed weld, including split UV vertices."""
    groups = np.unique(skin.position[:, :3].round(6), axis=0, return_inverse=True)[1].ravel()
    faces = groups[skin.triangles]
    if not seeds or any(type(i) is not int or i < 0 or i >= len(faces) for i in seeds):
        raise ValueError("Missing or out-of-range seam seed")
    return np.flatnonzero(np.isin(faces, faces[seeds]).any(1)).tolist()


def bake(assets, trace, tool, target, cfg):
    if target.exists() or target.is_symlink():
        raise FileExistsError(target)
    if cfg["schemaVersion"] != 1 or cfg["fps"] <= 0 or not cfg["contacts"]:
        raise ValueError("Invalid contact recipe")
    for layer in ("jacket", "body", "top"):
        path = assets / f"heroine/{layer}.glb"
        if hashlib.sha256(path.read_bytes()).hexdigest() != cfg[layer + "SHA256"]:
            raise ValueError(f"Panel topology mismatch for {layer}")
    fps = cfg["fps"]
    skins = {k: Skin(*parse_glb(assets / f"heroine/{k}.glb")) for k in ("jacket", "top", "body")}
    rows = []
    with trace.open(encoding="utf8") as src:
        for line in src:
            nodes = json.loads(line)["nodes"]
            key = nodes.get("heroine-jacket")
            if key and key["animation"]["clip"] == cfg["clip"]:
                rows.append(nodes)
    times = [row["heroine-jacket"]["animation"]["seconds"] for row in rows]
    if len(times) != cfg["samples"] or not np.allclose(np.diff(times), 1 / fps, rtol=0, atol=1e-8):
        raise ValueError("Complete fixed-step pose trace required")

    def read(s, node):
        W = np.tile(np.eye(4), (len(s.doc["nodes"]), 1, 1))
        for j in node["joints"]:
            W[j["index"]] = matrix(j["world"])
        return vertices(s, node), s.vertex_maps(W)[:, :3, :3]

    start = time.perf_counter()
    s = skins["jacket"]

    rest = s.position[:, :3]
    f = s.triangles.astype(int)
    _, first, g = np.unique(rest.round(6), axis=0, return_index=True, return_inverse=True)
    g = g.ravel()

    points, linear = map(np.stack, zip(*(read(s, row["heroine-jacket"]) for row in rows)))
    inner = np.stack([vertices(skins["top"], n["heroine-top"]) for n in rows])
    edges = np.unique(np.sort(np.stack([g[f.ravel()], g[np.roll(f, 1, axis=1).ravel()]], 1), 1), axis=0)

    def region(face, seeds, steps):
        if not seeds or any(type(i) is not int or i < 0 or i >= len(face) for i in seeds):
            raise ValueError("Missing or out-of-range panel seed")
        keep = np.zeros(len(face), bool)
        keep[seeds] = True
        for _ in range(steps):
            keep = np.isin(face, np.unique(face[keep])).any(1)
        return np.flatnonzero(keep)

    def solve(sheet, support, item):
        a, b = item["outer"], item["support"]
        mode = item.get("mode", "point")
        if mode not in ("point", "edge"):
            raise ValueError("Unknown contact primitive")
        core = np.unique(g[f[region(f, a, 1)]])
        fixed = support.triangles[region(support.triangles, b, 1)]
        obstacle = np.unique(fixed)
        fixedg = g[obstacle] if support is s else []
        move = np.setdiff1d(core, fixedg)
        for _ in range(2):
            move = np.setdiff1d(np.unique(edges[np.isin(edges, move).any(1)]), fixedg)
        border = edges[np.isin(edges, move).any(1) & (edges[:, 0] != edges[:, 1])]
        weld = np.unique(border)
        shaft = first[weld]
        mesh = points[:, shaft]
        coords = sheet[:, obstacle]
        allpoints = np.concatenate((mesh, coords), axis=1)
        pairs, crossings = [], []
        local = len(weld) + np.searchsorted(obstacle, fixed)
        if mode == "point":
            for i in np.searchsorted(weld, np.intersect1d(core, move)):
                for face, tri in zip(fixed, local, strict=True):
                    if support is s and weld[i] in g[face]:
                        continue
                    pairs.append([i, *tri])
        else:
            # Only named panels supply crossing edges. Their neighbours
            # transmit length constraints but introduce no new contacts.
            outer = g[f[a]]
            ends = np.stack([outer.ravel(), np.roll(outer, 1, axis=1).ravel()], axis=1)
            for u, v in np.unique(np.sort(ends, axis=1), axis=0):
                if u == v or u not in move or v not in move:
                    continue
                for face, tri in zip(fixed, local, strict=True):
                    if support is s and (u in g[face] or v in g[face]):
                        continue
                    for side in range(3):
                        crossings.append([*np.searchsorted(weld, [u, v]), *np.roll(tri, side)])
            if not crossings:
                raise ValueError("No disjoint edges in the requested panels")
        mobility = np.r_[np.isin(weld, move).astype(float), np.zeros(len(obstacle))]
        text = io.StringIO()
        print(
            2 if crossings else 1,
            len(mobility),
            len(border),
            len(pairs),
            len(rows),
            1 / fps,
            *(
                cfg["policy"][k]
                for k in ("gap", "reach", "limit", "edgeCompliance", "contactCompliance", "iterations")
            ),
            *([len(crossings)] if crossings else []),
            file=text,
        )
        np.savetxt(text, mobility, fmt="%g")
        np.savetxt(text, np.searchsorted(weld, border), fmt="%d")
        np.savetxt(text, pairs, fmt="%d")
        if crossings:
            np.savetxt(text, crossings, fmt="%d")
        np.savetxt(text, allpoints.reshape(-1, 3), fmt="%.11g")
        proc = subprocess.run([str(tool)], input=text.getvalue().encode(), capture_output=True, timeout=60)
        if proc.returncode:
            raise RuntimeError(proc.stderr[:180])
        data = np.loadtxt(io.BytesIO(proc.stdout))
        if data.shape != (len(rows), 2 + 3 * len(move)) or not np.isfinite(data).all():
            raise ValueError("Invalid native panel output")
        print("contacts", len(move), len(pairs), len(crossings), data[:, 0].mean(), data[:, 1].max(), flush=True)
        model = np.linalg.solve(linear[:, first[move]], data[:, 2:].reshape(len(rows), len(move), 3, 1))[
            ..., 0
        ]
        result = np.zeros_like(points)
        indices = np.flatnonzero(np.isin(g, move))
        result[:, indices] = model[:, np.searchsorted(move, g[indices])]
        return result

    # Face labels identify source panels, not times or individual corrective offsets.
    delta = np.zeros_like(points)
    region_labels = []
    for source in cfg["contacts"]:
        item = source.copy()
        layer = item["surface"]
        if layer not in ("jacket", "top"):
            raise ValueError("Expected a same-shell or inner-layer contact")
        if item.get("includeSeams"):
            item["outer"] = seam_neighbours(s, item["outer"])
            item["support"] = seam_neighbours(skins[layer], item["support"])
        delta += solve(points if layer == "jacket" else inner, skins[layer], item)
        region_labels.append(region(f, item["outer"], 1))
    names = s.mesh["extras"]["targetNames"]
    indices = [i for i, n in enumerate(names) if n.startswith(f"sleeve-area-{cfg['clip']}-")]
    weights = np.array(
        [[next(iter(row["heroine-jacket"]["morphs"].values()))[names[i]] for i in indices] for row in rows]
    )
    if not indices or not np.allclose(weights.sum(1), 1.0) or (weights < 0).any():
        raise ValueError("Expected a nonnegative partition of unity")
    track = delta.reshape(len(rows), -1)
    # Project contact samples into the existing time basis, with temporal regularization.
    smooth = np.diff(np.eye(len(indices)), axis=0)
    coeff = np.linalg.solve(weights.T @ weights + smooth.T @ smooth, weights.T @ track).reshape(
        len(indices), -1, 3
    )

    def filtered(coeff):
        # Each control affects a complete basis interval. Reject proposals on
        # neighboring primitives before fitting; the full trace remains the final gate.
        t = np.unique(weights.argmax(axis=0))
        frames = points[t]
        lengths = weights[t]
        planar = np.einsum(
            "tnij,tnj->tni", linear[t], (lengths @ coeff.reshape(len(indices), -1)).reshape(len(t), -1, 3)
        )
        action = np.linalg.norm(planar, axis=2).max(0)
        active = sleeve_mask(s, json.loads(CONFIG.read_bytes())["bones"])
        faceids = np.flatnonzero(active[f].any(1))
        orients = np.stack([orientation(rest, f[faceids], m)[0] for m in linear[t]])
        idx = g[f[faceids]]
        aux = np.stack([vertices(skins["body"], rows[i]["heroine-body"]) for i in t])
        layers = [frames[:, f[faceids]], inner[t][:, skins["top"].triangles], aux[:, skins["body"].triangles]]
        # Swept AABBs bound every scaled step along each predicted displacement.
        lows = [v.min(2) for v in layers]
        highs = [v.max(2) for v in layers]
        bbox = (frames + planar)[:, f[faceids]]
        lows[0] = np.minimum(lows[0], bbox.min(2))
        highs[0] = np.maximum(highs[0], bbox.max(2))
        grouped = np.unique(g[action > 1.0e-5])
        result = np.zeros_like(coeff)
        current = frames.copy()
        for k in grouped[np.argsort(-action[first[grouped]])]:
            ids = np.where(g == k)[0]
            affected = np.flatnonzero((idx == k).any(1))
            if not len(affected):
                continue
            faces = f[faceids[affected]]
            selectors = []
            for j in range(3):
                a, b, c = np.where(
                    np.all(
                        (lows[0][:, affected, None] <= highs[j][:, None])
                        & (highs[0][:, affected, None] >= lows[j][:, None]),
                        axis=-1,
                    )
                )
                if j == 0:
                    unique = ~(idx[affected[b], :, None] == idx[c, None, :]).any((1, 2))
                    a, b, c = a[unique], b[unique], c[unique]
                selectors.append((a, b, (current[a[:, None], f[faceids[c]]] if j == 0 else layers[j][a, c])))

            def metrics(alpha):
                sample = current[:, faces] + alpha * planar[:, faces] * (g[faces] == k)[None, :, :, None]
                if np.any(
                    np.sum(
                        np.cross(sample[:, :, 1] - sample[:, :, 0], sample[:, :, 2] - sample[:, :, 0])
                        * orients[:, affected],
                        axis=2,
                    )
                    < 0
                ):
                    return None
                scores = []
                for a, b, other in selectors:
                    pick = sample[a, b]
                    scores.append(int((crossing_mask(pick, other) | crossing_mask(other, pick)).sum()))
                return np.array(scores)

            base = metrics(0.0)
            if base is None:
                continue
            best = base
            scale = 0
            for alpha in (1.0, 0.5, 0.25):
                cost = metrics(alpha)
                if cost is not None and (cost <= base).all() and cost.sum() < best.sum():
                    scale = alpha
                    best = cost
            if scale:
                current[:, ids] += scale * planar[:, ids]
                result[:, ids] = scale * coeff[:, ids]
                print("accepted weld", k, "scale", scale, "gain", base - best, flush=True)
        # Check coupled corrections after local steps. Neighbourhood cost is the
        # aggregate number of contacts for each layer across the entire basis.

        verts = np.flatnonzero((action > 0) & ~np.any(result, axis=(0, 2)))
        focus = np.flatnonzero(np.isin(f[faceids], verts).any(1))
        region = f[faceids[focus]]
        pose = (lengths @ result.reshape(len(indices), -1)).reshape(len(t), -1, 3)
        basis = np.einsum("tnij,tnj->tni", linear[t], pose)
        reserve = frames + basis
        proposal = planar - basis

        def counts(v):
            total = np.zeros(3, dtype=int)
            for t0, xyz in enumerate(v):
                mesh = xyz[region]
                for j, other in enumerate([xyz[f[faceids]], layers[1][t0], layers[2][t0]]):
                    lo = other.min(1)
                    hi = other.max(1)
                    a, b = np.where(
                        np.all(
                            (mesh.min(1)[:, None] <= hi[None]) & (mesh.max(1)[:, None] >= lo[None]), axis=2
                        )
                    )
                    if j == 0:
                        mask = ~(idx[focus[a], :, None] == idx[b, None, :]).any((1, 2)) & (
                            (focus[a] < b) | ~np.isin(b, focus)
                        )
                        a, b = a[mask], b[mask]
                    if len(a):
                        total[j] += int(
                            (crossing_mask(mesh[a], other[b]) | crossing_mask(other[b], mesh[a])).sum()
                        )
            return total

        orig = counts(frames)
        print("basis gains", orig - counts(reserve), flush=True)
        for part in range(len(region_labels)):
            mask = np.zeros(len(rest), bool)
            mask[np.unique(f[region_labels[part]])] = True
            mask = np.isin(g, g[mask])
            for alpha in (1.0, 0.5, 0.25, 0.125):
                candidate = reserve + proposal * mask[None, :, None] * alpha
                gain = orig - counts(candidate)
                print("step", part, alpha, gain, flush=True)
                if np.all(gain >= 0):
                    reserve = candidate
                    result[:, mask] += alpha * (coeff[:, mask] - result[:, mask])
                    break
        return result

    coeff = filtered(bounded_tracks(coeff, cfg["policy"]["limit"]))
    if not np.isfinite(coeff).all() or np.linalg.norm(coeff, axis=-1).max() > cfg["policy"]["limit"]:
        raise ValueError("Projected coefficient exceeds the configured contact envelope")
    print("fit", len(indices), np.linalg.norm(coeff, axis=-1).max(), time.perf_counter() - start)
    binary = bytearray(s.binary)
    for i, d in zip(indices, coeff):
        t = s.primitive["targets"][i]
        t["POSITION"] = add_values(s.doc, binary, s.rows(t["POSITION"], 3) + d, "VEC3")
    s.doc["buffers"][0]["byteLength"] = len(binary)
    write_glb(target, s.doc, binary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("assets", "trace", "tool", "target"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--recipe", type=Path, default=Path(__file__).with_name("panels.json"))
    args = parser.parse_args()
    bake(
        args.assets,
        args.trace,
        args.tool,
        args.target,
        json.loads(args.recipe.read_bytes()),
    )

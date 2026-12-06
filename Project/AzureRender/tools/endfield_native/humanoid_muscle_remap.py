"""Dynamic Unity/Endfield Humanoid DOF muscle solver and glTF animation packer.

Derives each Humanoid bone's active DOF channel layout directly from the
Avatar's ``m_AxesArray`` limits instead of assuming standard Unity's fixed
2-DOF Foot + 1-DOF Toe muscle indices (137 scalar tracks). Games such as
Arknights: Endfield author 3-DOF Foot + 3-DOF Toe limits (143 scalar tracks),
which shifts Right Leg by +3 and both Arms/Fingers by +6.
"""
from __future__ import annotations

import copy
import json
import math
import struct
from pathlib import Path
from typing import Any

import numpy as np

# Mecanim body muscle traversal order:
# (human_bone_slot, placeholder_channel_count)
# Slot indices follow Unity Avatar m_HumanBoneIndex:
# 0:Hips 1:L_UpperLeg 2:R_UpperLeg 3:L_LowerLeg 4:R_LowerLeg 5:L_Foot 6:R_Foot
# 7:Spine 8:Chest 9:UpperChest 10:Neck 11:Head
# 12:L_Shoulder 13:R_Shoulder 14:L_UpperArm 15:R_UpperArm
# 16:L_LowerArm 17:R_LowerArm 18:L_Hand 19:R_Hand 20:L_Toes 21:R_Toes
BODY_MUSCLE_TRAVERSAL: tuple[tuple[int, int], ...] = (
    (7, 0),
    (8, 0),
    (9, 0),
    (10, 0),
    (11, 0),
    (-1, 6),  # LeftEye(2) + RightEye(2) + Jaw(2)
    (1, 0),
    (3, 0),
    (5, 0),
    (20, 0),
    (2, 0),
    (4, 0),
    (6, 0),
    (21, 0),
    (12, 0),
    (14, 0),
    (16, 0),
    (18, 0),
    (13, 0),
    (15, 0),
    (17, 0),
    (19, 0),
)


def _vec3(obj: dict[str, Any]) -> np.ndarray:
    return np.array([float(obj["X"]), float(obj["Y"]), float(obj["Z"])], dtype=np.float64)


def _quat(obj: dict[str, Any]) -> np.ndarray:
    q = np.array([float(obj["X"]), float(obj["Y"]), float(obj["Z"]), float(obj["W"])], dtype=np.float64)
    n = float(np.linalg.norm(q))
    return q / n if n > 1e-12 else np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)


def quat_mul(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ], dtype=np.float64)


def quat_inv(q: np.ndarray) -> np.ndarray:
    n2 = float(np.dot(q, q))
    return np.array([-q[0], -q[1], -q[2], q[3]], dtype=np.float64) / max(n2, 1e-12)


def quat_rot(q: np.ndarray, v: np.ndarray) -> np.ndarray:
    qv = np.array([v[0], v[1], v[2], 0.0], dtype=np.float64)
    return quat_mul(quat_mul(q, qv), quat_inv(q))[:3]


def quat_normalize(q: np.ndarray) -> np.ndarray:
    n = float(np.linalg.norm(q))
    return q / n if n > 1e-12 else np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)


def mat3_to_quat(r: np.ndarray) -> np.ndarray:
    tr = float(r[0, 0] + r[1, 1] + r[2, 2])
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        w = 0.25 * s
        x = (r[2, 1] - r[1, 2]) / s
        y = (r[0, 2] - r[2, 0]) / s
        z = (r[1, 0] - r[0, 1]) / s
    elif r[0, 0] > r[1, 1] and r[0, 0] > r[2, 2]:
        s = math.sqrt(1.0 + r[0, 0] - r[1, 1] - r[2, 2]) * 2.0
        w = (r[2, 1] - r[1, 2]) / s
        x = 0.25 * s
        y = (r[0, 1] + r[1, 0]) / s
        z = (r[0, 2] + r[2, 0]) / s
    elif r[1, 1] > r[2, 2]:
        s = math.sqrt(1.0 + r[1, 1] - r[0, 0] - r[2, 2]) * 2.0
        w = (r[0, 2] - r[2, 0]) / s
        x = (r[0, 1] + r[1, 0]) / s
        y = 0.25 * s
        z = (r[1, 2] + r[2, 1]) / s
    else:
        s = math.sqrt(1.0 + r[2, 2] - r[0, 0] - r[1, 1]) * 2.0
        w = (r[1, 0] - r[0, 1]) / s
        x = (r[0, 2] + r[2, 0]) / s
        y = (r[1, 2] + r[2, 1]) / s
        z = 0.25 * s
    return quat_normalize(np.array([x, y, z, w], dtype=np.float64))


def muscle_to_local_quat(axis_row: dict[str, Any], mx: float, my: float, mz: float) -> np.ndarray:
    sgn = _vec3(axis_row["m_Sgn"])
    lmin = _vec3(axis_row["m_Limit"]["m_Min"])
    lmax = _vec3(axis_row["m_Limit"]["m_Max"])
    angles = [
        m * (lmax[i] if m >= 0.0 else -lmin[i]) * sgn[i]
        for i, m in enumerate((mx, my, mz))
    ]
    tx = math.tan(angles[0] * 0.5)
    ty = math.tan(angles[1] * 0.5)
    tz = math.tan(angles[2] * 0.5)
    swing = quat_normalize(np.array([tx, ty + tx * tz, tz - tx * ty, 1.0], dtype=np.float64))
    pre = _quat(axis_row["m_PreQ"])
    post = _quat(axis_row["m_PostQ"])
    return quat_normalize(quat_mul(quat_mul(pre, swing), quat_inv(post)))


def build_humanoid_dof_layout(avatar: dict[str, Any], *, start_channel: int = 42) -> tuple[dict[int, tuple[int, int, int]], int]:
    """Build slot -> (ch_x, ch_y, ch_z) directly from Avatar m_AxesArray limits."""
    human = avatar["m_Avatar"]["m_Human"]
    sk = human["m_Skeleton"]
    axes = sk["m_AxesArray"]
    axes_id = [int(n["m_AxesId"]) for n in sk["m_Node"]]
    hbi = [int(i) for i in human["m_HumanBoneIndex"]]

    ch = start_channel
    mapping: dict[int, tuple[int, int, int]] = {}
    for slot, placeholder in BODY_MUSCLE_TRAVERSAL:
        if slot < 0:
            ch += placeholder
            continue
        node = hbi[slot]
        if node < 0:
            continue
        ax_idx = axes_id[node]
        if ax_idx < 0:
            continue
        ax = axes[ax_idx]
        lmin = _vec3(ax["m_Limit"]["m_Min"])
        lmax = _vec3(ax["m_Limit"]["m_Max"])
        dofs = [-1, -1, -1]
        # Unity Mecanim emits muscle curves in Z (Front-Back/Down-Up/Stretch), Y (In-Out/Left-Right), X (Twist) order.
        for axis in (2, 1, 0):
            if abs(lmin[axis]) > 1e-6 or abs(lmax[axis]) > 1e-6:
                dofs[axis] = ch
                ch += 1
        mapping[slot] = (dofs[0], dofs[1], dofs[2])
    return mapping, ch


def unity_to_gltf_trs(t: np.ndarray, q: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Exact S = diag(-1, 1, 1) handedness reflection from Unity LH to glTF RH."""
    return (
        np.array([-t[0], t[1], t[2]], dtype=np.float64),
        quat_normalize(np.array([q[0], -q[1], -q[2], q[3]], dtype=np.float64)),
    )


def _fk_human(parents: list[int], local_t: list[np.ndarray], local_q: list[np.ndarray]) -> tuple[list[np.ndarray], list[np.ndarray]]:
    n = len(parents)
    wt: list[np.ndarray] = [np.zeros(3, dtype=np.float64)] * n
    wq: list[np.ndarray] = [np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)] * n
    for i in range(n):
        p = parents[i]
        if p < 0:
            wt[i] = local_t[i].copy()
            wq[i] = local_q[i].copy()
        else:
            wt[i] = wt[p] + quat_rot(wq[p], local_t[i])
            wq[i] = quat_normalize(quat_mul(wq[p], local_q[i]))
    return wt, wq


def _body_frame_quat(wt: list[np.ndarray], hbi: list[int]) -> np.ndarray:
    p_l = 0.5 * (wt[hbi[14]] + wt[hbi[1]])
    p_r = 0.5 * (wt[hbi[15]] + wt[hbi[2]])
    p_up = 0.5 * (wt[hbi[14]] + wt[hbi[15]])
    p_dn = 0.5 * (wt[hbi[1]] + wt[hbi[2]])
    right = p_r - p_l
    right /= max(float(np.linalg.norm(right)), 1e-12)
    up = p_up - p_dn
    up /= max(float(np.linalg.norm(up)), 1e-12)
    fwd = np.cross(right, up)
    fwd /= max(float(np.linalg.norm(fwd)), 1e-12)
    up = np.cross(fwd, right)
    up /= max(float(np.linalg.norm(up)), 1e-12)
    return mat3_to_quat(np.column_stack([right, up, fwd]))


def solve_humanoid_clip(
    avatar: dict[str, Any],
    float_samples: list[dict[str, Any]],
    *,
    max_hand_ik_error_m: float = 0.08,
    max_foot_ik_error_m: float = 0.22,
    max_lr_asymmetry_m: float = 0.03,
) -> dict[str, Any]:
    """Solve all Humanoid bones in Unity space and enforce FK-vs-IK symmetry gate."""
    human = avatar["m_Avatar"]["m_Human"]
    sk = human["m_Skeleton"]
    axes = sk["m_AxesArray"]
    pose = human["m_SkeletonPose"]["m_X"]
    parents = [int(n["m_ParentId"]) for n in sk["m_Node"]]
    axes_id = [int(n["m_AxesId"]) for n in sk["m_Node"]]
    tos = avatar["m_TOS"]
    node_paths = [str(tos[str(nid)]) for nid in sk["m_ID"]]
    hbi = [int(i) for i in human["m_HumanBoneIndex"]]
    masses = [float(m) for m in human["m_HumanBoneMass"]]
    scale = float(human["m_Scale"])
    msum = sum(m for sl, m in enumerate(masses) if m > 0.0 and hbi[sl] >= 0)
    hips_node = hbi[0]

    mapping, end_channel = build_humanoid_dof_layout(avatar)
    ref_t = [_vec3(p["t"]) for p in pose]
    ref_q = [_quat(p["q"]) for p in pose]

    frames_out: list[dict[str, Any]] = []
    ik_errors: dict[str, list[float]] = {"L_Foot": [], "R_Foot": [], "L_Hand": [], "R_Hand": []}

    for sample in float_samples:
        vals = sample["values"]
        if len(vals) < end_channel:
            raise ValueError(f"Scalar frame has {len(vals)} tracks; Avatar DOF layout requires at least {end_channel}")
        local_t = [t.copy() for t in ref_t]
        local_q = [q.copy() for q in ref_q]
        for slot, (tx, ty, tz) in mapping.items():
            node = hbi[slot]
            ax = axes[axes_id[node]]
            local_q[node] = muscle_to_local_quat(
                ax,
                float(vals[tx]) if tx >= 0 else 0.0,
                float(vals[ty]) if ty >= 0 else 0.0,
                float(vals[tz]) if tz >= 0 else 0.0,
            )

        local_t[hips_node] = np.zeros(3, dtype=np.float64)
        wt0, _ = _fk_human(parents, local_t, local_q)
        q_avg = _body_frame_quat(wt0, hbi)
        root_t = np.array(vals[7:10], dtype=np.float64) * scale
        root_q = quat_normalize(np.array(vals[10:14], dtype=np.float64))
        delta_q = quat_mul(root_q, quat_inv(q_avg))
        local_q[hips_node] = quat_normalize(quat_mul(delta_q, local_q[hips_node]))

        wt1, _ = _fk_human(parents, local_t, local_q)
        com = sum(m * wt1[hbi[sl]] for sl, m in enumerate(masses) if m > 0.0 and hbi[sl] >= 0) / msum
        local_t[hips_node] = root_t - com
        wt, wq = _fk_human(parents, local_t, local_q)

        for label, sl, ik_base in (("L_Foot", 5, 14), ("R_Foot", 6, 21), ("L_Hand", 18, 28), ("R_Hand", 19, 35)):
            ik_t = np.array(vals[ik_base:ik_base + 3], dtype=np.float64) * scale
            target_w = root_t + quat_rot(root_q, ik_t)
            ik_errors[label].append(float(np.linalg.norm(wt[hbi[sl]] - target_w)))

        frames_out.append({
            "time": float(sample["time"]),
            "local_t": local_t,
            "local_q": local_q,
            "world_t": wt,
            "world_q": wq,
        })

    metrics = {
        k: {"mean_m": float(np.mean(v)), "max_m": float(np.max(v))}
        for k, v in ik_errors.items()
    }
    hand_asym = abs(metrics["L_Hand"]["mean_m"] - metrics["R_Hand"]["mean_m"])
    foot_asym = abs(metrics["L_Foot"]["mean_m"] - metrics["R_Foot"]["mean_m"])
    if max(metrics["L_Hand"]["max_m"], metrics["R_Hand"]["max_m"]) > max_hand_ik_error_m:
        raise ValueError(f"Solved Hand FK exceeded IK gate: {metrics}")
    if max(metrics["L_Foot"]["max_m"], metrics["R_Foot"]["max_m"]) > max_foot_ik_error_m:
        raise ValueError(f"Solved Foot FK exceeded IK gate: {metrics}")
    if hand_asym > max_lr_asymmetry_m or foot_asym > max_lr_asymmetry_m:
        raise ValueError(f"Solved Left/Right symmetry exceeded gate: hand={hand_asym:.4f}m foot={foot_asym:.4f}m")

    return {
        "dof_layout": {str(k): list(v) for k, v in mapping.items()},
        "body_channel_end": end_channel,
        "node_paths": node_paths,
        "hips_node": hips_node,
        "ik_metrics": metrics,
        "frames": frames_out,
    }


def _node_full_paths(doc: dict[str, Any]) -> tuple[list[str], dict[int, int]]:
    nodes = doc["nodes"]
    parents: dict[int, int] = {}
    for i, node in enumerate(nodes):
        for c in node.get("children", []):
            parents[c] = i
    paths: list[str] = []
    for i in range(len(nodes)):
        parts: list[str] = []
        cur: int | None = i
        while cur is not None:
            parts.append(nodes[cur].get("name", f"node_{cur}"))
            cur = parents.get(cur)
        paths.append("/".join(reversed(parts)))
    return paths, parents


def _compute_bind_world(doc: dict[str, Any], parents: dict[int, int]) -> tuple[list[np.ndarray], list[np.ndarray]]:
    nodes = doc["nodes"]
    n = len(nodes)
    wt: list[np.ndarray | None] = [None] * n
    wq: list[np.ndarray | None] = [None] * n

    def resolve(i: int) -> tuple[np.ndarray, np.ndarray]:
        if wt[i] is not None:
            return wt[i], wq[i]  # type: ignore[return-value]
        nd = nodes[i]
        lt = np.array(nd.get("translation", [0.0, 0.0, 0.0]), dtype=np.float64)
        lq = quat_normalize(np.array(nd.get("rotation", [0.0, 0.0, 0.0, 1.0]), dtype=np.float64))
        p = parents.get(i)
        if p is None:
            wt[i], wq[i] = lt, lq
        else:
            pt, pq = resolve(p)
            wt[i] = pt + quat_rot(pq, lt)
            wq[i] = quat_normalize(quat_mul(pq, lq))
        return wt[i], wq[i]  # type: ignore[return-value]

    for i in range(n):
        resolve(i)
    return wt, wq  # type: ignore[return-value]


def build_gltf_clip_tracks(
    glb_doc: dict[str, Any],
    solved: dict[str, Any],
    *,
    qvvf_samples: list[dict[str, Any]] | None = None,
    qvvf_bound_tracks: list[dict[str, Any]] | None = None,
    additive_qvvf_samples: list[dict[str, Any]] | None = None,
    additive_qvvf_bound_tracks: list[dict[str, Any]] | None = None,
    additive_bone_names: set[str] | None = None,
    pelvis_follow_bones: set[str] | None = None,
    strip_bone_names: set[str] | None = None,
    close_loop: bool = True,
    root_y_offset: float = 0.0,
) -> tuple[np.ndarray, dict[int, tuple[np.ndarray, np.ndarray]]]:
    """Map Unity-solved Humanoid + QVVF frames onto a glTF skeleton's local TRS."""
    nodes = glb_doc["nodes"]
    paths, parents = _node_full_paths(glb_doc)
    bind_wt, bind_wq = _compute_bind_world(glb_doc, parents)

    # Match glTF node index by suffix of skeleton path (e.g. Root/Bip001/...)
    suffix_to_glb: dict[str, int] = {}
    name_to_glb: dict[str, int] = {}
    for i, full in enumerate(paths):
        parts = full.split("/")
        for start in range(len(parts)):
            suf = "/".join(parts[start:])
            if suf not in suffix_to_glb:
                suffix_to_glb[suf] = i
        nm = nodes[i].get("name", "")
        if nm and nm not in name_to_glb:
            name_to_glb[nm] = i

    frames = solved["frames"]
    num_frames = len(frames)
    times = np.array([f["time"] for f in frames], dtype=np.float32)

    # Pre-index QVVF tracks -> glTF node index
    def index_qvvf(bound: list[dict[str, Any]] | None, allow_names: set[str] | None = None) -> dict[int, int]:
        out: dict[int, int] = {}
        if not bound:
            return out
        for row in bound:
            sp = row.get("source_transform_path")
            if not sp:
                continue
            bn = sp.split("/")[-1]
            if allow_names is not None and bn not in allow_names:
                continue
            # Match by path suffix from Root/...
            idx = None
            if "Root/" in sp:
                idx = suffix_to_glb.get(sp[sp.index("Root/"):])
            if idx is None:
                idx = name_to_glb.get(bn)
            if idx is not None:
                out[idx] = int(row["track"])
        return out

    qvvf_map = index_qvvf(qvvf_bound_tracks)
    add_map = index_qvvf(additive_qvvf_bound_tracks, additive_bone_names)

    # Index solved Humanoid nodes -> glTF node index
    human_paths = solved["node_paths"]
    human_to_glb: dict[int, int] = {}
    for hi, hp in enumerate(human_paths):
        gi = suffix_to_glb.get(hp)
        if gi is None:
            gi = name_to_glb.get(hp.split("/")[-1])
        if gi is not None and hi > 0:  # skip Root node 0 (keep glTF Root at origin)
            human_to_glb[gi] = hi

    hips_glb = next((gi for gi, hi in human_to_glb.items() if hi == solved["hips_node"]), name_to_glb["Bip001"])
    pelvis_glb = name_to_glb.get("Bip001_Pelvis", hips_glb)

    # Compute bind-pose relative offsets from Pelvis for pelvis_follow_bones (e.g. quan_jnt)
    follow_offsets: dict[int, tuple[np.ndarray, np.ndarray]] = {}
    if pelvis_follow_bones:
        p_wt = bind_wt[pelvis_glb]
        p_wq = bind_wq[pelvis_glb]
        p_wq_inv = quat_inv(p_wq)
        for bn in pelvis_follow_bones:
            if bn in name_to_glb and name_to_glb[bn] not in add_map:
                gi = name_to_glb[bn]
                rel_t = quat_rot(p_wq_inv, bind_wt[gi] - p_wt)
                rel_q = quat_normalize(quat_mul(p_wq_inv, bind_wq[gi]))
                follow_offsets[gi] = (rel_t, rel_q)

    strip_indices = {name_to_glb[bn] for bn in (strip_bone_names or set()) if bn in name_to_glb}

    # Gather animated glTF nodes: all skin joints
    skin_joints = set(glb_doc["skins"][0]["joints"]) if glb_doc.get("skins") else set(range(len(nodes)))
    target_nodes = sorted(skin_joints - strip_indices)

    tracks_t: dict[int, np.ndarray] = {ni: np.zeros((num_frames, 3), dtype=np.float64) for ni in target_nodes}
    tracks_q: dict[int, np.ndarray] = {ni: np.zeros((num_frames, 4), dtype=np.float64) for ni in target_nodes}

    # Evaluate per frame in parent-first topological order
    topo: list[int] = []
    visited: set[int] = set()

    def visit(i: int) -> None:
        if i in visited:
            return
        p = parents.get(i)
        if p is not None:
            visit(p)
        visited.add(i)
        topo.append(i)

    for i in range(len(nodes)):
        visit(i)

    for fi in range(num_frames):
        f = frames[fi]
        cur_lt: list[np.ndarray] = [np.array(nd.get("translation", [0.0, 0.0, 0.0]), dtype=np.float64) for nd in nodes]
        cur_lq: list[np.ndarray] = [quat_normalize(np.array(nd.get("rotation", [0.0, 0.0, 0.0, 1.0]), dtype=np.float64)) for nd in nodes]
        cur_wt: list[np.ndarray] = [np.zeros(3, dtype=np.float64)] * len(nodes)
        cur_wq: list[np.ndarray] = [np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)] * len(nodes)

        # Apply QVVF first (in Unity space -> glTF space), then Humanoid muscles, then additive overrides
        q_frame = qvvf_samples[min(fi, len(qvvf_samples) - 1)]["tracks"] if qvvf_samples else None
        a_frame = additive_qvvf_samples[min(fi, len(additive_qvvf_samples) - 1)]["tracks"] if additive_qvvf_samples else None

        for ni in topo:
            if ni in strip_indices:
                pass
            elif ni in add_map and a_frame is not None:
                tr = a_frame[add_map[ni]]
                lt, lq = unity_to_gltf_trs(np.array(tr["translation"], dtype=np.float64), np.array(tr["rotation"], dtype=np.float64))
                if root_y_offset != 0.0 and nodes[ni].get("name") in (pelvis_follow_bones or set()):
                    lt = lt + np.array([0.0, root_y_offset, 0.0], dtype=np.float64)
                cur_lt[ni], cur_lq[ni] = lt, lq
            elif ni in human_to_glb:
                hi = human_to_glb[ni]
                # Convert solved Unity world rotation/position into glTF parent-local space!
                ut_w, uq_w = unity_to_gltf_trs(f["world_t"][hi], f["world_q"][hi])
                p = parents.get(ni)
                p_wt = cur_wt[p] if p is not None else np.zeros(3, dtype=np.float64)
                p_wq = cur_wq[p] if p is not None else np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)
                cur_lq[ni] = quat_normalize(quat_mul(quat_inv(p_wq), uq_w))
                if hi == solved["hips_node"]:
                    if root_y_offset != 0.0:
                        ut_w = ut_w + np.array([0.0, root_y_offset, 0.0], dtype=np.float64)
                    cur_lt[ni] = quat_rot(quat_inv(p_wq), ut_w - p_wt)
            elif ni in qvvf_map and q_frame is not None:
                tr = q_frame[qvvf_map[ni]]
                lt, lq = unity_to_gltf_trs(np.array(tr["translation"], dtype=np.float64), np.array(tr["rotation"], dtype=np.float64))
                cur_lt[ni], cur_lq[ni] = lt, lq

            p = parents.get(ni)
            if p is None:
                cur_wt[ni] = cur_lt[ni]
                cur_wq[ni] = cur_lq[ni]
            else:
                cur_wt[ni] = cur_wt[p] + quat_rot(cur_wq[p], cur_lt[ni])
                cur_wq[ni] = quat_normalize(quat_mul(cur_wq[p], cur_lq[ni]))

        # Apply pelvis-follow bones (e.g. quan_jnt when not driven by additive clip)
        if follow_offsets:
            p_wt = cur_wt[pelvis_glb]
            p_wq = cur_wq[pelvis_glb]
            for gi, (rel_t, rel_q) in follow_offsets.items():
                des_wt = p_wt + quat_rot(p_wq, rel_t)
                des_wq = quat_normalize(quat_mul(p_wq, rel_q))
                gp = parents.get(gi)
                gp_wt = cur_wt[gp] if gp is not None else np.zeros(3, dtype=np.float64)
                gp_wq = cur_wq[gp] if gp is not None else np.array([0.0, 0.0, 0.0, 1.0], dtype=np.float64)
                cur_lt[gi] = quat_rot(quat_inv(gp_wq), des_wt - gp_wt)
                cur_lq[gi] = quat_normalize(quat_mul(quat_inv(gp_wq), des_wq))

        for ni in target_nodes:
            tracks_t[ni][fi] = cur_lt[ni]
            tracks_q[ni][fi] = cur_lq[ni]

    # Enforce shortest-arc quaternion continuity & optional seamless loop closure
    result: dict[int, tuple[np.ndarray, np.ndarray]] = {}
    for ni in target_nodes:
        t_arr = tracks_t[ni]
        q_arr = tracks_q[ni]
        if close_loop and num_frames >= 3:
            # Smoothly blend last 3 frames to match frame 0 so loop seam is strictly zero
            blend_n = min(4, num_frames // 6)
            for k in range(1, blend_n + 1):
                fi = num_frames - k
                alpha = float(blend_n + 1 - k) / float(blend_n + 1)
                t_arr[fi] = (1.0 - alpha) * t_arr[fi] + alpha * t_arr[0]
                q0 = q_arr[0]
                if float(np.dot(q_arr[fi], q0)) < 0.0:
                    q0 = -q0
                q_arr[fi] = quat_normalize((1.0 - alpha) * q_arr[fi] + alpha * q0)
            t_arr[-1] = t_arr[0].copy()
            q_arr[-1] = q_arr[0].copy()
        for fi in range(1, num_frames):
            if float(np.dot(q_arr[fi - 1], q_arr[fi])) < 0.0:
                q_arr[fi] = -q_arr[fi]
        result[ni] = (t_arr.astype(np.float32), q_arr.astype(np.float32))
    return times, result


def read_glb(path: Path) -> tuple[dict[str, Any], bytes]:
    raw = path.read_bytes()
    magic, version, _ = struct.unpack_from("<III", raw, 0)
    if magic != 0x46546C67 or version != 2:
        raise ValueError(f"Not a glTF 2.0 GLB: {path}")
    jlen, jtype = struct.unpack_from("<II", raw, 12)
    if jtype != 0x4E4F534A:
        raise ValueError("Missing GLB JSON chunk")
    doc = json.loads(raw[20:20 + jlen].decode("utf-8"))
    bin_off = 20 + jlen
    blen, btype = struct.unpack_from("<II", raw, bin_off)
    if btype != 0x004E4942:
        raise ValueError("Missing GLB BIN chunk")
    return doc, raw[bin_off + 8:bin_off + 8 + blen]


def write_glb(path: Path, doc: dict[str, Any], bin_data: bytes) -> None:
    doc = copy.deepcopy(doc)
    pad_bin = (-len(bin_data)) % 4
    bin_padded = bin_data + (b"\x00" * pad_bin)
    doc["buffers"] = [{"byteLength": len(bin_padded)}]
    jbytes = json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    pad_json = (-len(jbytes)) % 4
    jbytes += b" " * pad_json
    total = 12 + 8 + len(jbytes) + 8 + len(bin_padded)
    header = struct.pack("<III", 0x46546C67, 2, total)
    jhdr = struct.pack("<II", len(jbytes), 0x4E4F534A)
    bhdr = struct.pack("<II", len(bin_padded), 0x004E4942)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + jhdr + jbytes + bhdr + bin_padded)


def replace_glb_animation(
    doc: dict[str, Any],
    blob: bytearray,
    clip_index: int,
    clip_name: str,
    times: np.ndarray,
    tracks: dict[int, tuple[np.ndarray, np.ndarray]],
) -> None:
    """Replace an animation slot in-place by appending fresh accessors/bufferViews."""
    def append_array(arr: np.ndarray, acc_type: str, include_minmax: bool = False) -> int:
        raw = np.ascontiguousarray(arr, dtype=np.float32).tobytes()
        pad = (-len(blob)) % 4
        if pad:
            blob.extend(b"\x00" * pad)
        bv_idx = len(doc["bufferViews"])
        doc["bufferViews"].append({
            "buffer": 0,
            "byteOffset": len(blob),
            "byteLength": len(raw),
        })
        blob.extend(raw)
        acc: dict[str, Any] = {
            "bufferView": bv_idx,
            "componentType": 5126,
            "count": int(arr.shape[0]),
            "type": acc_type,
        }
        if include_minmax:
            acc["min"] = [float(arr.min())]
            acc["max"] = [float(arr.max())]
        acc_idx = len(doc["accessors"])
        doc["accessors"].append(acc)
        return acc_idx

    time_acc = append_array(times.astype(np.float32), "SCALAR", include_minmax=True)
    samplers: list[dict[str, Any]] = []
    channels: list[dict[str, Any]] = []
    for ni, (t_arr, q_arr) in sorted(tracks.items()):
        t_acc = append_array(t_arr, "VEC3")
        s_t = len(samplers)
        samplers.append({"input": time_acc, "interpolation": "LINEAR", "output": t_acc})
        channels.append({"sampler": s_t, "target": {"node": ni, "path": "translation"}})

        q_acc = append_array(q_arr, "VEC4")
        s_q = len(samplers)
        samplers.append({"input": time_acc, "interpolation": "LINEAR", "output": q_acc})
        channels.append({"sampler": s_q, "target": {"node": ni, "path": "rotation"}})

    anim_obj = {"name": clip_name, "channels": channels, "samplers": samplers}
    while len(doc["animations"]) <= clip_index:
        doc["animations"].append({"name": "", "channels": [], "samplers": []})
    doc["animations"][clip_index] = anim_obj

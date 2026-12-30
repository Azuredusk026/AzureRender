"""Bake Unity Avatar muscle curves into local glTF bone rotations and hip motion."""
from collections import defaultdict
from dataclasses import dataclass
import math

import numpy as np

from unity_clip_bindings import Channel
from unity_mesh import vector
from unity_source import external


def muscle_axes():
    # Mecanim muscle names are semantic, independent of the target's bone names.
    result = {}

    def bind(bone, label, z, y=None, x=None):
        for axis, suffix in enumerate((x, y, z)):
            if suffix:
                result[label + " " + suffix] = (bone, axis)

    for bone in ("Spine", "Chest", "UpperChest"):
        bind(bone, bone, "Front-Back", "Left-Right", "Twist Left-Right")
    for bone in ("Neck", "Head"):
        bind(bone, bone, "Nod Down-Up", "Tilt Left-Right", "Turn Left-Right")
    bind("Jaw", "Jaw", "Close", "Left-Right")
    for side in ("Left", "Right"):
        bind(side+"Eye", side+" Eye", "Down-Up", "In-Out")
        bind(side+"UpperLeg", side+" Upper Leg", "Front-Back", "In-Out", "Twist In-Out")
        bind(side+"LowerLeg", side+" Lower Leg", "Stretch", x="Twist In-Out")
        bind(side+"Foot", side+" Foot", "Up-Down", "Twist In-Out")
        bind(side+"Toes", side+" Toes", "Up-Down")
        bind(side+"Shoulder", side+" Shoulder", "Down-Up", "Front-Back")
        bind(side+"UpperArm", side+" Arm", "Down-Up", "Front-Back", "Twist In-Out")
        bind(side+"LowerArm", side+" Forearm", "Stretch", x="Twist In-Out")
        bind(side+"Hand", side+" Hand", "Down-Up", "In-Out")
        for finger in ("Thumb", "Index", "Middle", "Ring", "Little"):
            prefix = side+"Hand."+finger+"."
            result[prefix+"Spread"] = (side+finger+"Proximal", 1)
            for i, joint in enumerate(("Proximal", "Intermediate", "Distal"), 1):
                result[prefix+str(i)+" Stretched"] = (side+finger+joint, 2)
    return result


MUSCLES = muscle_axes()
GOALS = ("LeftFoot", "RightFoot", "LeftHand", "RightHand")
ROOT = {f"Root{prop}.{axis}" for prop, axes in (("T", "xyz"), ("Q", "xyzw")) for axis in axes}
EFFECTORS = {key.replace("Root", goal) for key in ROOT for goal in GOALS}
FLIP_Q = np.array([-1., -1., 1., 1.])
FLIP_T = np.array([1., 1., -1.])


def unpack(value):
    if isinstance(value, str):
        return np.frombuffer(bytes.fromhex(value), dtype="<i4").tolist()
    return [int(v) for v in value]


def has_human(compiler, animator):
    source = external(compiler.project, compiler.resource_ref(animator.data["m_Avatar"]), "Avatar")
    human = source.data.get("m_Avatar", {}).get("m_Human", {})
    human = human.get("data", human)
    return bool(source.data.get("m_HumanDescription", {}).get("m_Human") or
                any(i >= 0 for i in unpack(human.get("m_HumanBoneIndex", []))))


def unit(v):
    length = np.linalg.norm(v, axis=-1, keepdims=True)
    if not np.isfinite(length).all() or np.any(length < 1e-10):
        raise ValueError("Degenerate Humanoid rotation or body frame")
    return v/length


def quat(data):
    return unit(np.array(vector(data, "xyzw", [0, 0, 0, 1])))


def inverse(q):
    return q * [-1, -1, -1, 1]


def multiply(a, b):
    av, bv = a[..., :3], b[..., :3]
    aw, bw = a[..., 3:], b[..., 3:]
    return np.concatenate((aw*bv + bw*av + np.cross(av, bv),
                           aw*bw - np.sum(av*bv, axis=-1, keepdims=True)), axis=-1)


def rotate(q, v):
    xyz = q[..., :3]
    return v + 2*np.cross(xyz, np.cross(xyz, v) + q[..., 3:]*v)


def body_rotation(right, up):
    # Construct the orthonormal body basis, then take the largest quaternion
    # component. This also covers rotations by pi, where the trace vanishes.
    x = unit(right)
    z = unit(np.cross(x, up))
    y = np.cross(z, x)
    xx, xy, xz = x.T
    yx, yy, yz = y.T
    zx, zy, zz = z.T
    candidates = np.array([
        [1+xx-yy-zz, xy+yx, xz+zx, yz-zy],
        [xy+yx, 1-xx+yy-zz, yz+zy, zx-xz],
        [xz+zx, yz+zy, 1-xx-yy+zz, xy-yx],
        [yz-zy, zx-xz, xy-yx, 1+xx+yy+zz]]).transpose(2, 0, 1)
    return unit(candidates[np.arange(len(x)), np.argmax(candidates.diagonal(axis1=1, axis2=2), axis=1)])


@dataclass
class Bone:
    node: int
    pre: np.ndarray
    post: np.ndarray
    signs: np.ndarray
    minimum: np.ndarray
    maximum: np.ndarray
    midpoint: np.ndarray | None = None

    @classmethod
    def read(cls, node, axis, rest, description):
        if axis is None:
            limit = description.get("m_Limit", {})
            if int(limit.get("m_Modified", 0)) == 0:
                raise ValueError("Missing Avatar axes or explicit joint limits for " + description["m_BoneName"])
            # HumanDescription limits are degrees. The serialized axes below use radians.
            return cls(node, rest, quat({}), np.ones(3), np.radians(vector(limit["m_Min"], "xyz")),
                       np.radians(vector(limit["m_Max"], "xyz")))
        limit = axis["m_Limit"]
        length = float(axis.get("m_Length", 0))
        if not math.isfinite(length) or length < 0:
            raise ValueError("Invalid Avatar axis m_Length")
        post = quat(axis["m_PostQ"])
        # The segment runs along the muscle frame's X axis. Transform its
        # midpoint to joint-local space before applying the animated pose.
        midpoint = rotate(post, np.array([length/2, 0, 0])) if length else None
        return cls(node, quat(axis["m_PreQ"]), inverse(post),
                   np.array(vector(axis["m_Sgn"], "xyz")), np.array(vector(limit["m_Min"], "xyz")),
                   np.array(vector(limit["m_Max"], "xyz")), midpoint)


def read_bones(data, model, paths):
    nodes = model.data["nodes"]
    by_name = defaultdict(list)
    for i, node in enumerate(nodes):
        by_name[node["name"]].append(i)
    human = data.get("m_Avatar", {}).get("m_Human", {})
    human = human.get("data", human)
    skeleton = human.get("m_Skeleton", {})
    skeleton = skeleton.get("data", skeleton)
    axes = skeleton.get("m_AxesArray", [])
    ids = unpack(skeleton.get("m_ID", []))
    tos = data.get("m_TOS", {})
    indexed, skeleton_nodes = {}, {}
    for i, row in enumerate(skeleton.get("m_Node", [])):
        axis = int(row.get("m_AxesId", -1))
        if axis < 0:
            continue
        if axis >= len(axes) or i >= len(ids):
            raise ValueError("Invalid Avatar skeleton axis or transform ID")
        path = tos.get(str(ids[i] & 0xffffffff), tos.get(str(ids[i]), ""))
        if not path:
            raise ValueError("Missing Avatar transform path for skeleton ID " + str(ids[i]))
        relative = path.removeprefix(nodes[0]["name"] + "/")
        node = paths.get(path, paths.get(relative))
        candidates = by_name[path.rsplit("/", 1)[-1]]
        if node is None and len(candidates) == 1:
            node = candidates[0]
        if node is not None:
            if node in indexed:
                raise ValueError("Duplicate Avatar skeleton path " + path)
            indexed[node] = axes[axis]
            skeleton_nodes[i] = node
    # Packed Avatar tables identify the owning skeleton node independently
    # of the artist's bone labels. Older layouts omit UpperChest.
    order = body_order(human)
    tables = [(order, unpack(human.get("m_HumanBoneIndex", [])))]
    for side in ("Left", "Right"):
        hand = human.get("m_"+side+"Hand", {})
        fingers = [side+finger+joint for finger in ("Thumb", "Index", "Middle", "Ring", "Little")
                   for joint in ("Proximal", "Intermediate", "Distal")]
        tables.append((fingers, unpack(hand.get("data", hand).get("m_HandBoneIndex", []))))
    semantic = {}
    for names, table in tables:
        if table and len(table) != len(names):
            raise ValueError("Unexpected Avatar human bone table size")
        for name, i in zip(names, table):
            if i < 0:
                continue
            if i not in skeleton_nodes:
                raise ValueError("Unresolved Avatar skeleton index for " + name)
            semantic[name] = skeleton_nodes[i]
    bones = {}
    for row in data.get("m_HumanDescription", {}).get("m_Human", []):
        name = row["m_BoneName"]
        bone = row["m_HumanName"].replace(" ", "")
        candidates = by_name[name]
        if bone in semantic:
            candidates = [n for n in candidates if n == semantic[bone]]
        elif len(candidates) > 1:
            candidates = [n for n in candidates if n in indexed]
        if len(candidates) != 1 or bone in bones:
            raise ValueError("Unresolved or duplicate Avatar bone " + name)
        node = candidates[0]
        rest = np.asarray(nodes[node].get("rotation", [0, 0, 0, 1])) * FLIP_Q
        bones[bone] = Bone.read(node, indexed.get(node), rest, row)
    for name, node in semantic.items():
        if name not in bones:
            bones[name] = Bone.read(node, indexed[node], None, {})
    if not bones or len({b.node for b in bones.values()}) != len(bones):
        raise ValueError("Expected distinct Avatar human bone bindings")
    return bones, human


def sample(rows, time):
    """Evaluate the scalar Hermite curve with held endpoints and constant steps."""
    times, incoming, values, outgoing = rows.T
    if len(times) == 1:
        return np.full_like(time, values[0])
    i = np.searchsorted(times, time, side="right").clip(1, len(times)-1)
    dt = times[i] - times[i-1]
    u = ((time-times[i-1])/dt).clip(0, 1)
    left, right = values[i-1], values[i]
    a, b = outgoing[i-1], incoming[i]
    step = np.isinf(a) | np.isinf(b)
    result = left + (right-left)*(3-2*u)*u*u + dt*u*(1-u)*(
        (1-u)*np.where(step, 0, a) - u*np.where(step, 0, b))
    return np.where(step & (u < 1), left, result)


def sample_times(curves, rate):
    end = max(v[-1, 0] for v in curves.values())
    if not (0 < rate <= 1000 and math.isfinite(end) and 0 <= end and end*rate <= 100000):
        raise ValueError("Invalid or excessive Humanoid sampling interval")
    # Keep off-grid authored keys, especially both sides of step discontinuities.
    times = [np.arange(math.ceil(end*rate))/rate, np.array([end])]
    for curve in curves.values():
        source = curve[:, 0]
        times.append(source[np.abs(source*rate - np.rint(source*rate)) > .001])
        step = np.isinf(curve[1:, 1]) | np.isinf(curve[:-1, 3])
        if step.any():
            edges = source[1:][step].astype("<f4")
            times.extend([edges, np.nextafter(edges, np.float32(-np.inf))])
    native = np.unique(np.concatenate(times).astype("<f4"))
    if len(native) > 100001:
        raise ValueError("Excessive Humanoid key count")
    return native.astype(float)


def components(curves, times, prefix, base):
    values = np.broadcast_to(base, (len(times), base.shape[-1])).astype(float, copy=True)
    for i, key in enumerate("xyzw"[:values.shape[1]]):
        if prefix+"."+key in curves:
            values[:, i] = sample(curves[prefix+"."+key], times)
    return values


def local_rotations(bones, muscles, times):
    names = list(muscles)
    if not names:
        return {}
    bound = [bones[name] for name in names]
    values = np.zeros((len(names), len(times), 3))
    for i, name in enumerate(names):
        for axis, rows in muscles[name].items():
            values[i, :, axis] = sample(rows, times)
    minimum = np.array([b.minimum for b in bound])[:, None, :]
    maximum = np.array([b.maximum for b in bound])[:, None, :]
    signs = np.array([b.signs for b in bound])[:, None, :]
    angles = values * np.where(values >= 0, maximum, -minimum) * signs
    x, y, z = np.moveaxis(np.tan(angles*.5), 2, 0)
    swing = unit(np.stack((x, y + x*z, z - x*y, np.ones_like(x)), axis=-1))
    pre = np.array([bone.pre for bone in bound])[:, None, :]
    post = np.array([bone.post for bone in bound])[:, None, :]
    result = unit(multiply(multiply(pre, swing), post))
    return {b.node: q for b, q in zip(bound, result)}


BODY_ORDER = ("Hips", "LeftUpperLeg", "RightUpperLeg", "LeftLowerLeg", "RightLowerLeg",
              "LeftFoot", "RightFoot", "Spine", "Chest", "UpperChest", "Neck", "Head",
              "LeftShoulder", "RightShoulder", "LeftUpperArm", "RightUpperArm", "LeftLowerArm",
              "RightLowerArm", "LeftHand", "RightHand", "LeftToes", "RightToes", "LeftEye", "RightEye", "Jaw")


def body_order(human):
    indices = unpack(human.get("m_HumanBoneIndex", []))
    return tuple(b for b in BODY_ORDER if b != "UpperChest") if len(indices) == 24 else BODY_ORDER


class AvatarRig:
    """One binding for an expanded Animator. All source meshes use the same node indices."""
    def __init__(self, compiler, animator, model, paths):
        source = external(compiler.project, compiler.resource_ref(animator.data["m_Avatar"]), "Avatar")
        self.bones, human = read_bones(source.data, model, paths)
        self.scale = float(human.get("m_Scale", 1))
        if not math.isfinite(self.scale) or self.scale <= 0:
            raise ValueError("Invalid Avatar human scale")
        self.nodes = model.data["nodes"]
        self.parents = {child: i for i, n in enumerate(self.nodes) for child in n.get("children", [])}
        weights = list(map(float, human.get("m_HumanBoneMass", [])))
        if not math.isfinite(sum(weights)) or any(weight < 0 for weight in weights):
            raise ValueError("Invalid Avatar m_HumanBoneMass")
        self.masses = {self.bones[k].node: m for k, m in zip(body_order(human), weights) if k in self.bones and m}
        self.midpoints = {b.node: b.midpoint for b in self.bones.values()
                          if b.node in self.masses and b.midpoint is not None}
        self.report = {"source": compiler.project.relative(source.path), "animator": animator.source_id,
                       "fileID": source.source_id, "humanScale": self.scale,
                       "bones": {k: b.node for k, b in self.bones.items()}, "clips": 0,
                       "mappedMuscles": 0, "rootTracks": 0, "effectorTracks": 0, "goalNodes": {},
                       "neutralAbsent": 0, "unmapped": 0, "rotationChannels": 0}
        compiler.humanoid.append(self.report)

    def hip_motion(self, rotations, curves, times):
        """Convert normalized body centre and orientation into the target hip's parent space."""
        hips = self.bones["Hips"].node
        frame = ("LeftUpperArm", "RightUpperArm", "LeftUpperLeg", "RightUpperLeg")
        required = set(self.masses) | {self.bones[b].node for b in frame if b in self.bones} | {hips}
        for i in list(required):
            while i in self.parents:
                i = self.parents[i]
                required.add(i)
        positions, orientation, scales = {}, {}, {}
        for i in sorted(required):
            node = self.nodes[i]
            q = rotations.get(i)
            if q is None:
                q = np.asarray(node.get("rotation", [0, 0, 0, 1])) * FLIP_Q
            t = np.asarray(node.get("translation", [0, 0, 0])) * FLIP_T
            s = np.asarray(node.get("scale", [1, 1, 1]))
            if i in self.parents:
                p = self.parents[i]
                t = positions[p] + rotate(orientation[p], scales[p]*t)
                q = multiply(orientation[p], q)
                s = scales[p]*s
            positions[i], orientation[i], scales[i] = t, q, s

        parent = self.parents.get(hips)
        parent_q = orientation.get(parent, quat({}))
        parent_t = positions.get(parent, np.zeros(3))
        parent_s = scales.get(parent, np.ones(3))
        if np.any(np.abs(parent_s) < 1e-10):
            raise ValueError("Zero-scale Humanoid parent")
        body = quat({})
        if all(name in self.bones for name in frame):
            la, ra, ll, rl = [np.broadcast_to(positions[self.bones[b].node], (len(times), 3)) for b in frame]
            body = body_rotation(ra+rl-la-ll, la+ra-ll-rl)
        target_q = unit(components(curves, times, "RootQ", body))
        delta = multiply(target_q, inverse(body))
        rotations[hips] = unit(multiply(inverse(parent_q), multiply(delta, orientation[hips])))
        centre = positions[hips]
        if self.masses:
            moment = sum(m*positions[i] for i, m in self.masses.items())
            for i, offset in self.midpoints.items():
                moment = moment + self.masses[i]*rotate(orientation[i], scales[i]*offset)
            centre = moment/sum(self.masses.values())
        target = components(curves, times, "RootT", centre/self.scale)*self.scale
        world = target - rotate(delta, centre-positions[hips])
        return hips, rotate(inverse(parent_q), world-parent_t)/parent_s, target, target_q

    def goal_node(self, goal):
        # Keep the body-relative targets available for IK consumers without
        # overwriting the muscle pose of an Animator with foot IK disabled.
        nodes = self.report["goalNodes"]
        if goal not in nodes:
            name = "Goal_" + goal
            siblings = self.nodes[0].setdefault("children", [])
            while any(self.nodes[i]["name"] == name for i in siblings):
                name += "_"
            nodes[goal] = len(self.nodes)
            siblings.append(len(self.nodes))
            self.nodes.append({"name": name, "extras": {"humanoidGoal": goal}})
        return nodes[goal]

    def bake(self, obj, curves, project):
        muscles, root, targets = defaultdict(dict), {}, {}
        for attribute, rows in curves.items():
            if attribute in ROOT:
                root[attribute] = rows
                self.report["rootTracks"] += 1
                continue
            if attribute in EFFECTORS:
                targets[attribute] = rows
                self.report["effectorTracks"] += 1
                continue
            if attribute in MUSCLES:
                bone, axis = MUSCLES[attribute]
                if bone in self.bones:
                    muscles[bone][axis] = rows
                    self.report["mappedMuscles"] += 1
                    continue
                if not np.any(rows[:, 2]) and not np.any(rows[:, (1, 3)]):
                    self.report["neutralAbsent"] += 1
                    continue
            self.report["unmapped"] += 1
            project.warning(obj, attribute, "unmapped-humanoid-muscle")
        if not muscles and not root and not targets:
            return []
        times = sample_times(curves, float(obj.data.get("m_SampleRate", 60)))
        rotations = local_rotations(self.bones, muscles, times)
        channels = []

        def emit(node, target, values):
            if len(times) > 2 and np.array_equal(values, np.broadcast_to(values[0], values.shape)):
                channels.append(Channel(node, target, [times[0], times[-1]], values[[0, -1]].astype("<f4"), "LINEAR"))
            else:
                channels.append(Channel(node, target, times.tolist(), values.astype("<f4"), "LINEAR"))

        body_t, body_q = np.zeros(3), quat({})
        if root:
            if "Hips" not in self.bones:
                raise ValueError("Humanoid body motion requires Avatar Hips")
            hips, translation, body_t, body_q = self.hip_motion(rotations, root, times)
            emit(hips, "translation", translation*FLIP_T)
        for goal in GOALS:
            if any(key.startswith(goal+"T.") for key in targets):
                offset = components(targets, times, goal+"T", np.zeros(3))*self.scale
                emit(self.goal_node(goal), "translation", (body_t + rotate(body_q, offset))*FLIP_T)
            if any(key.startswith(goal+"Q.") for key in targets):
                q = unit(components(targets, times, goal+"Q", quat({})))
                rotations[self.goal_node(goal)] = multiply(body_q, q)
        for node, values in rotations.items():
            q = values*FLIP_Q
            flip = np.sum(q[1:]*q[:-1], axis=-1) < 0
            q[1:] *= np.cumprod(np.where(flip, -1., 1.))[:, None]
            emit(node, "rotation", q)
        self.report["clips"] += 1
        self.report["rotationChannels"] += len(rotations.keys() - set(self.report["goalNodes"].values()))
        return channels

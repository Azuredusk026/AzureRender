"""Compile independent text clips in a bounded pool. The caller owns ordering and publication."""
from concurrent.futures import ProcessPoolExecutor
from contextlib import contextmanager
from copy import deepcopy

from unity_mesh import Model
from unity_source import Project, local


def compile_one(root, limit, strict, path, file_id, paths, bindings, avatar):
    from unity_animation import clip
    project = Project(root, limit, index=False)
    project.strict = strict
    obj = project.objects(path).get(file_id)
    if obj is None or obj.kind != "AnimationClip":
        raise ValueError("Expected AnimationClip at " + project.relative(path) + "#" + file_id)
    model = Model()
    model.data["nodes"] = avatar.nodes
    result = clip(model, obj, paths, bindings, 0, project, avatar)
    return result, project.dependencies, project.warnings, avatar.report


def merge(task, project, avatar, index):
    result, dependencies, warnings, report = task.result()
    for name, digest in dependencies.items():
        if project.dependencies.setdefault(name, digest) != digest:
            raise ValueError("Source changed while importing: " + name)
    project.warnings.extend(warnings)
    for key in ("clips", "mappedMuscles", "rootTracks", "effectorTracks", "neutralAbsent",
                "unmapped", "rotationChannels"):
        avatar.report[key] += report[key]
    # Workers append their own optional goal nodes. Allocate the shared nodes
    # in controller traversal order, just like serial compilation.
    goals = {i: avatar.goal_node(name) for name, i in report["goalNodes"].items()}
    for channel in result.transforms:
        channel.node = goals.get(channel.node, channel.node)
    result.index = index
    return result


def motion_sources(controller, docs):
    visited = set()
    def walk(key):
        if key in visited:
            return
        visited.add(key)
        machine = docs[key].data
        for child in machine.get("m_ChildStates", []):
            yield docs[local(child["m_State"])].data
        for child in machine.get("m_ChildStateMachines", []):
            yield from walk(local(child["m_StateMachine"]))
    for layer in controller.data["m_AnimatorLayers"]:
        yield from walk(local(layer["m_StateMachine"]))


@contextmanager
def clip_batch(project, controller, docs, paths, bindings, avatar):
    if avatar is None or project.clip_workers == 1:
        yield {}
        return
    snapshot = deepcopy(avatar)
    pending = {}
    with ProcessPoolExecutor(max_workers=project.clip_workers) as pool:
        for state in motion_sources(controller, docs):
            ref = state.get("m_Motion", {})
            if not ref.get("guid") or local(ref) == "0":
                continue
            path = project.resolve(ref)
            key = ref["guid"], local(ref), float(state.get("m_Speed", 1))
            if path.suffix == ".anim" and key not in pending:
                pending[key] = pool.submit(compile_one, project.root, project.max_asset_bytes, project.strict,
                                           path, local(ref), paths, bindings, snapshot)
        try:
            yield pending
        finally:
            for task in pending.values():
                task.cancel()

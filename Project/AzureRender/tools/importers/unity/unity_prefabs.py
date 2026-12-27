"""Compile referenced prefab definitions once, without spawning them in the owning scene."""
from collections import defaultdict
from hashlib import sha256

from unity_source import local, write_json


def references(value, field=""):
    if isinstance(value, list):
        for i, child in enumerate(value):
            yield from references(child, f"{field}[{i}]")
    elif isinstance(value, dict):
        if "fileID" in value and value.get("guid") and local(value) != "0":
            yield field, value
        else:
            for name, child in value.items():
                yield from references(child, field+"."+name if field else name)


def target(compiler, file_id):
    # 100100000 is the conventional prefab asset ID, even for text exports
    # containing only the root GameObject and its components.
    if file_id == "100100000" and file_id not in compiler.source_ids:
        roots = compiler.children["0"]
        if len(roots) != 1:
            raise ValueError("Prefab asset reference requires one root")
        return "GameObject", "node-"+roots[0]
    key = compiler.source_ids.get(file_id)
    if key is None:
        raise ValueError("Unresolved external prefab fileID " + file_id)
    obj = compiler.docs[key]
    owner = key if obj.kind == "GameObject" else local(obj.data.get("m_GameObject"))
    if owner not in compiler.owners:
        raise ValueError("External prefab target lacks a transform: " + file_id)
    return obj.kind, "node-"+compiler.owners[owner]


class PrefabLibrary:
    def __init__(self):
        self.cache = {}
        self.active = set()

    def collect(self, compiler):
        project = compiler.project
        uses = defaultdict(list)
        for key, obj in compiler.docs.items():
            for field, ref in references(obj.data):
                path = project.paths.get(ref["guid"].lower())
                if path is None and local(ref) == "100100000":
                    # Unity's prefab main object is identifiable even when the
                    # referenced asset is missing from the metadata index.
                    raise ValueError("Unresolved Unity GUID " + ref["guid"] + " for prefab " + field)
                if path is None or path.suffix.lower() != ".prefab":
                    continue
                path = project.resolve(ref)
                uses[path, local(ref)].append({"owner": key, "field": field})
        result = []
        for (path, file_id), owners in sorted(uses.items(), key=lambda item: (project.relative(item[0][0]), item[0][1])):
            if path in self.active:
                raise ValueError("Cyclic external prefab reference: " + project.relative(path))
            if path not in self.cache:
                self.active.add(path)
                try:
                    token = sha256(project.relative(path).encode("utf-8")).hexdigest()[:20]
                    name = "prefab-" + token + ".azureprefab"
                    child = type(compiler)(project, path, compiler.output, self, token+"-")
                    child.lightmaps.update(compiler.lightmaps)
                    document = child.level(path)
                    write_json(compiler.output / name, document)
                    self.cache[path] = name, child
                finally:
                    self.active.remove(path)
            name, child = self.cache[path]
            kind, node = target(child, file_id)
            result.append({"source": project.relative(path), "fileID": file_id, "asset": "assets:/"+name,
                           "targetKind": kind, "targetNode": node, "references": owners})
        return result

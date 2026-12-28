"""Persistent local Player cache must not become part of the exported package."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))


class OutputInventory(unittest.TestCase):
    def test_shared_mesh_keeps_distinct_transform_owners_across_refresh(self):
        from augment_package import _binding_transforms
        from types import SimpleNamespace
        ref = {"fileID": "80", "guid": "abc"}
        docs = {k: SimpleNamespace(kind="MeshFilter", data={"m_Mesh": ref, "m_GameObject": {"fileID": k}})
                for k in ("a", "b")}
        project = SimpleNamespace(relative=lambda path: path, resolve=lambda item: "shape.asset")
        compiler = SimpleNamespace(docs=docs, project=project, resource_ref=lambda item: item, components={},
                                   owners={"a": "10", "b": "11"}, transforms={"10": None, "11": None})
        binding = {"source": "shape.asset", "fileID": "80", "transform": "10"}
        rows = [dict(binding, node="mesh-10"), dict(binding, node="mesh-11"),
                dict(binding, renderer="11", node="mesh-10", meshNode=7)]
        for _ in range(2):
            result = _binding_transforms(compiler, rows)
            self.assertEqual([x["transform"] for x in result], ["10", "11", "11"])

    def test_repeated_mount_excludes_runtime_cache_but_includes_assets(self):
        from compile import register_outputs
        with TemporaryDirectory() as folder:
            package = Path(folder)
            for name in ["project.azureproject", "assets/view.rml", "assets/cache/view.png",
                         ".azure/cache/records/db.azcache", ".azure/cache/project.lock", ".azure/cache/pipeline.azpc"]:
                target = package / name
                target.parent.mkdir(exist_ok=True, parents=True)
                target.write_bytes(b"source")
            identity = str(uuid.uuid4())
            outputs = register_outputs(package, identity, 1)
            self.assertEqual(set(outputs), {"project.azureproject", "assets/view.rml", "assets/view.rml.azmeta",
                                            "assets/cache/view.png", "assets/cache/view.png.azmeta"})
            (package / ".azure/cache/pipeline.azpc").write_bytes(b"warm")
            self.assertEqual(outputs, register_outputs(package, identity, 4))

    def test_builtin_windows_match_owner_and_never_fall_back_to_another_primitive(self):
        from augment_package import _binding_transforms
        from types import SimpleNamespace
        guid = "0000000000000000e000000000000000"
        ref = {"fileID": "10210", "guid": guid}
        docs = {k: SimpleNamespace(kind="MeshFilter", path="a.unity",
                                   data={"m_Mesh": ref, "m_GameObject": {"fileID": k}})
                for k in ("a", "b")}
        project = SimpleNamespace(relative=lambda path: path, resolve=lambda item: {}[item["guid"]])
        compiler = SimpleNamespace(docs=docs, project=project, resource_ref=lambda item: item, components={},
                                   owners={"a": "10", "b": "11"}, transforms={"10": None, "11": None})
        old = {"source": "a.unity", "fileID": "10210", "builtin": guid}
        rows = [dict(old, node="mesh-11"), dict(old, node="mesh-10"),
                dict(old, node="mesh-12"), dict(old, node="mesh-10", fileID="12")]
        result = _binding_transforms(compiler, rows)
        self.assertEqual([x.get("transform") for x in result], ["11", "10", None, None])

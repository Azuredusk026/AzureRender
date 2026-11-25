"""Stage the source window glass material and its two stable room slot assignments."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from uuid import UUID


def stage(engine, original, level_path, destination):
    sys.path.insert(0, str(engine.resolve()))
    from tools.npr_room.pbr_materials import staging_metadata
    from tools.npr_room.reference_inventory import META_GUID
    from tools.npr_room.room_transparent_surfaces import transparent_document
    from tools.npr_room.skinned_mesh_export import UnityScene
    if destination.exists():
        raise FileExistsError(destination)
    material = original / "Assets/Material/mt_glass.mat"
    if hashlib.sha256(material.read_bytes()).hexdigest() != "d07e029a635f5704fc7a950d05ac904cadbe3debfae99f83044c8cde3b8c4093":
        raise ValueError("Window glass differs from the frozen source")
    guid, = META_GUID.findall(material.with_suffix(".mat.meta").read_text(encoding="utf8"))
    identity = str(UUID(hex=guid))
    if identity != "0b33036d-d8fc-0e84-ea4a-e8a1ca30cc10":
        raise ValueError("Window glass identity differs")
    scene = UnityScene(material)
    material_id, = [i for i, d in scene.documents.items() if d[0] == 21]
    surface = transparent_document(scene.read(material_id))
    level = json.loads(level_path.read_bytes())
    nodes = {n["id"]: n for n in level["nodes"]}
    assignments = []
    for key, name in (("unity-7858", "m_window_glass"), ("unity-7230", "m_window_part_glass")):
        node = nodes[level["sceneImports"]["RoomScene"]["nodeMap"][key]]
        slot = "name:unity-slot-0"
        if node.get("name") != name or not node.get("resourceId") or node.get("materialSlots", {}).get(slot) not in (None, identity):
            raise ValueError(f"Source mesh or slot differs: {key}")
        assignments.append({"id": node["id"], "materialSlots": {slot: identity}})
    with TemporaryDirectory(dir=destination.parent) as temporary:
        root = Path(temporary) / "candidate"
        folder = root / "original-transparent"
        folder.mkdir(parents=True)
        profile = folder / "window-glass.azurematerial"
        profile.write_text(json.dumps(surface, indent=2), encoding="utf8", newline="\r\n")
        staging_metadata(profile, guid, [])
        (root / "slots.json").write_text(json.dumps(assignments, indent=2), encoding="utf8")
        root.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("engine", "original", "level", "destination"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    stage(args.engine, args.original, args.level, args.destination)

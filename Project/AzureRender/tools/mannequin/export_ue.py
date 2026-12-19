"""Unreal Python commandlet. Run in a disposable template project via prepare.py."""
from pathlib import Path

import unreal

OUT = Path(__file__).resolve().parent / "exports"
ROOT = "/Game/Characters/Mannequins/"
ACTIONS = ("MM_Idle", "Walk/MF_Unarmed_Walk_Fwd", "Jog/MF_Unarmed_Jog_Fwd",
           "Jump/MM_Jump", "Jump/MM_Fall_Loop", "Jump/MM_Land")


def asset(name):
    obj = unreal.load_asset(ROOT + name)
    if not obj:
        raise ValueError(f"Missing UE template object {name}")
    return obj


def export(obj, ext, options=None):
    task = unreal.AssetExportTask()
    task.object = obj
    task.filename = str(OUT / (obj.get_name() + ext))
    task.automated = True
    task.prompt = False
    task.replace_identical = False
    if options is not None:
        task.options = options
    if not unreal.Exporter.run_asset_export_task(task):
        raise RuntimeError(f"Failed to export {obj.get_name()}: {list(task.errors)}")


def main():
    OUT.mkdir()
    mesh = asset("Meshes/SKM_Manny_Simple")
    opts = unreal.GLTFExportOptions()
    for key, value in dict(export_preview_mesh=True, export_source_model=False,
                           export_vertex_skin_weights=True, export_animation_sequences=True,
                           export_vertex_colors=False, export_morph_targets=False,
                           make_skinned_meshes_root=True,
                           bake_material_inputs=unreal.GLTFMaterialBakeMode.DISABLED,
                           texture_image_format=unreal.GLTFTextureImageFormat.NONE).items():
        opts.set_editor_property(key, value)
    export(mesh, ".glb", opts)
    for clip in ACTIONS:
        sequence = asset("Anims/Unarmed/" + clip)
        # UE may have stored Quinn as the preview mesh on these shared sequences.
        sequence.set_preview_skeletal_mesh(mesh)
        export(sequence, ".glb", opts)
    for slot in ("01", "02"):
        for kind in ("D", "MRA"):
            export(asset(f"Textures/Manny/T_Manny_{slot}_{kind}"), ".tga")
    (OUT / "version.txt").write_text(unreal.SystemLibrary.get_engine_version(), encoding="utf8")


main()

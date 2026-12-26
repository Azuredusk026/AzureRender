"""Read-only structural census of a Unity Assets tree. Publishes aggregate counts only."""
import argparse
from collections import Counter, defaultdict
from itertools import chain
import json
import os
from pathlib import Path
import re

from unity_source import GUID, project_root
from unity_volume_types import IDENTIFIERS, assembly_type

TEXT_TYPES = {".unity", ".prefab", ".mat", ".controller", ".anim", ".asset", ".mask", ".overridecontroller", ".mixer", ".lighting"}
HEADER = re.compile(rb"^--- !u!([0-9]+) &(-?\d+)(?: stripped)?[ \t\r]*$", re.M)
REFERENCE = re.compile(rb"\{\s*fileID:\s*(-?\d+)(?:\s*,\s*guid:\s*([a-fA-F0-9]{32}))?[^{}\r\n]*\}")
BLOCK_REFERENCE = re.compile(rb"^[ \t]*(?:-[ \t]+)?fileID:[ \t]*(-?\d+)[ \t]*\r?$(?:\n[ \t]+guid:[ \t]*([a-fA-F0-9]{32})[ \t]*\r?$)?", re.M)
FIELD = re.compile(rb"^  (\w+):[ \t]*([^\r\n]{0,100})", re.M)
PROPERTIES = re.compile(rb"^    - ([^:\r\n ]+):", re.M)
MORPH = re.compile(rb"^    attribute:[ \t]*(blendShape\.)?", re.M)
MESH_CHANNEL = re.compile(rb"^    - stream:\s*\d+\s+offset:\s*\d+\s+format:\s*(\d+)\s+dimension:\s*(\d+)",re.M)
CLASSES = {1:"GameObject",4:"Transform",20:"Camera",21:"Material",23:"MeshRenderer",33:"MeshFilter",
           43:"Mesh",48:"Shader",74:"AnimationClip",89:"Cubemap",90:"Avatar",91:"AnimatorController",95:"Animator",
           104:"RenderSettings",108:"Light",114:"MonoBehaviour",115:"MonoScript",137:"SkinnedMeshRenderer",
           157:"LightmapSettings",212:"SpriteRenderer",213:"Sprite",215:"ReflectionProbe",224:"RectTransform",
           258:"LightProbes",259:"LightProbeGroup",319:"AvatarMask",1001:"PrefabInstance",1101:"AnimatorStateTransition",
           1102:"AnimatorState",1107:"AnimatorStateMachine",206:"BlendTree",1120:"LightingDataAsset",
           29:"OcclusionCullingSettings",196:"NavMeshSettings",28:"Texture2D",241:"AudioMixerController",243:"AudioMixerGroupController",244:"AudioMixerEffectController",850595691:"LightingSettings"}
MATERIAL_KEYS = set(b"_Color _BaseColor _Glossiness _Smoothness _Cull _Mode _Surface _AlphaClip _Cutoff _Metallic "
                    b"_EmissionColor _BaseMap _MainTex _BumpMap _EmissionMap _MaskMap _MetallicGlossMap "
                    b"_Ramp _RampTex _ShadowColorLut _BumpScale".split())
TRACKS = set(b"m_PositionCurves m_RotationCurves m_ScaleCurves m_FloatCurves m_EulerCurves m_PPtrCurves "
             b"m_CompressedRotationCurves m_Events".split())
BUILTINS = {b"0000000000000000f000000000000000",b"0000000000000000e000000000000000",
            b"0000000000000000d000000000000000"}


def importer_ids(meta, extension):
    # FileIDs explicitly declared by Unity metadata have stronger evidence than a class convention.
    declared = {v.encode() for v in re.findall(r"(?m)^\s*(?:mainObjectFileID|internalID):\s*(-?\d+)\s*$",meta)}
    declared.update(v.encode() for v in re.findall(r"(?m)^  - first:\s*\r?\n      \d+: (-?\d+)\s*$",meta))
    known = {".cs": b"11500000", ".shader": b"4800000", ".ogg": b"8300000", ".wav": b"8300000",
             ".mp3": b"8300000", ".ttf": b"12800000", ".otf": b"12800000",
             ".compute": b"7200000", ".txt": b"4900000", ".unity": b"102900000"}
    convention = known.get(extension)
    if extension in {".png", ".jpg", ".jpeg", ".tga", ".exr", ".hdr"} and "TextureImporter:" in meta:
        shape = re.search(r"(?m)^  textureShape:\s*(\d+)",meta)
        if not shape or shape[1] == "1":
            convention = b"2800000"
        elif shape[1] == "2":
            convention = b"8900000"
    return declared, convention


def flags(body):
    result={}
    for match in FIELD.finditer(body):
        field,value=match.groups()
        result[field]=value.strip()
    return result


def assess(kind,body,metrics,vertex_formats,guid_paths):
    # Only enum codes, aggregate booleans and counts leave this function.
    if kind=="Material":
        saved = re.search(rb"^  m_SavedProperties:[^\n]*\n(.*?)(?=^  [A-Za-z_]|\Z)", body, re.M|re.S)
        keys = set(PROPERTIES.findall(saved[1])) if saved else set()
        metrics["materialPropertiesCandidate"]+=len(keys&MATERIAL_KEYS)
        metrics["materialPropertiesUnmapped"]+=len(keys-MATERIAL_KEYS)
        metrics["materialsWithUnmappedProperties"]+=bool(keys-MATERIAL_KEYS)
        return
    if kind not in {"Mesh","AnimationClip","AnimatorStateTransition","AnimatorStateMachine",
                    "SkinnedMeshRenderer","LightmapSettings","LightingDataAsset","LightProbes","ReflectionProbe","MonoBehaviour"}:
        return
    field=flags(body)
    if kind=="Mesh":
        metrics["meshesWithInlineVertices"]+=bool(re.search(rb"^    _typelessdata: [a-fA-F0-9]{2}",body,re.M))
        metrics["meshesWithInlineIndices"]+=bool(re.search(rb"^  m_IndexBuffer: ['\"]?[a-fA-F0-9]{2}",body,re.M))
        metrics["meshesWithBindPoses"]+=b"m_BindPose" in field and field[b"m_BindPose"]!=b"[]"
        metrics["meshesWithShapeChannels"]+=bool(re.search(rb"^    channels:\s*\r?\n    - ",body,re.M))
        for fmt,dimension in MESH_CHANNEL.findall(body):
            if int(dimension)&15:
                vertex_formats[str(int(fmt))]+=1
    elif kind=="AnimationClip":
        infinite = 0
        for track in TRACKS:
            if track in field and field[track]!=b"[]":
                metrics["clipsWith."+track.decode()]+=1
                if track in (b"m_FloatCurves",b"m_PositionCurves",b"m_RotationCurves",b"m_ScaleCurves",b"m_EulerCurves"):
                    section = re.search(rb"^  "+track+rb":[^\n]*\n(.*?)(?=^  [A-Za-z_]|\Z)",body,re.M|re.S)
                    if section:
                        block = section[1]
                        fields = len(re.findall(rb"(?im)^        (?:inSlope|outSlope):[^\r\n]*?[-+]?\.?inf(?:inity)?(?=[\s,}])",block))
                        metrics["curveRows."+track.decode()] += len(re.findall(rb"^  - ",block,re.M))
                        metrics["infiniteSlopeFields."+track.decode()] += fields
                        infinite += fields
                        if track==b"m_EulerCurves":
                            for mode in re.findall(rb"^      m_RotationOrder: (\d+)",block,re.M):
                                metrics["eulerRotationOrder."+str(int(mode))] += 1
        metrics["clipsWithInfiniteTangentFields"] += bool(infinite)
        section = re.search(rb"^  m_FloatCurves:[^\n]*\n(.*?)(?=^  [A-Za-z_]|\Z)", body, re.M|re.S)
        for attribute in re.findall(rb"^    attribute:[ \t]*([^\r\n]+)", section[1] if section else b"", re.M):
            if attribute.startswith(b"blendShape."):
                group = "blendShape"
            elif attribute.startswith((b"m_LocalPosition.", b"m_LocalRotation.", b"m_LocalScale.")):
                group = "transformComponent"
            elif attribute.startswith((b"m_LocalEulerAngles.", b"localEulerAngles")):
                group = "eulerComponent"
            elif attribute.startswith((b"material.", b"materials.")):
                group = "material"
            else:
                group = "other"
            metrics["floatCurveRows."+group] += 1
        metrics["clipsWithMuscleClipField"] += b"m_MuscleClip" in field
        metrics["clipsWithBindingConstantField"] += b"m_ClipBindingConstant" in field
    elif kind=="AnimatorStateTransition":
        has_exit=field.get(b"m_HasExitTime")==b"1"
        conditions=b"m_Conditions" in field and field[b"m_Conditions"]!=b"[]"
        key="exitAndConditions" if has_exit and conditions else "exitOnly" if has_exit else "conditionsOnly" if conditions else "unconditional"
        metrics["transitions."+key]+=1
    elif kind=="AnimatorStateMachine":
        metrics["machinesWithChildMachines"]+=b"m_ChildStateMachines" in field and field[b"m_ChildStateMachines"]!=b"[]"
    elif kind=="SkinnedMeshRenderer":
        metrics["skinnedRenderersWithBones"]+=b"m_Bones" in field and field[b"m_Bones"]!=b"[]"
    elif kind in ("LightingDataAsset","LightmapSettings"):
        metrics["lightingDocumentsWithAtlasList"]+=b"m_Lightmaps" in field and field[b"m_Lightmaps"]!=b"[]"
        metrics["lightingDocumentsWithRendererTable"]+=b"m_LightmappedRendererData" in field and field[b"m_LightmappedRendererData"]!=b"[]"
        for index in re.findall(rb"^    lightmapIndex: (-?\d+)",body,re.M):
            metrics["bakedRendererTableRows"] += 1
            metrics["bakedRendererTableRowsWithAtlasIndex"] += int(index) not in (-1,-2,65534,65535)
    elif kind=="LightProbes":
        metrics["bakedProbeCoefficientRows"] += len(re.findall(rb"^  - sh\[ *0\]:",body,re.M))
        metrics["bakedProbeTetrahedra"] += len(re.findall(rb"^      - indices\[0\]:",body,re.M))
    elif kind=="ReflectionProbe":
        for key in (b"m_BakedTexture",b"m_CustomBakedTexture"):
            if re.search(rb"^  "+key+rb":\s*\{fileID:\s*(?!0\b)-?\d+",body,re.M):
                metrics["reflectionProbesWith."+key.decode()] += 1
    elif kind=="MonoBehaviour":
        profile_field = b"sharedProfile" in field or b"m_SharedProfile" in field
        if profile_field:
            metrics["volumeComponentsWithProfileField"]+=1
        script_type = IDENTIFIERS.get(field.get(b"m_EditorClassIdentifier", b"").decode(errors="replace"))
        if not script_type:
            script = re.search(rb"^  m_Script:[ \t]*(?:\{[ \t]*|\r?\n[ \t]+)fileID:[ \t]*(-?\d+)(?:,[ \t]*|[ \t]*\r?\n[ \t]+)guid:[ \t]*([a-fA-F0-9]{32})", body, re.M)
            if script:
                paths = guid_paths.get(script[2].lower(), [])
                if len(paths) == 1:
                    script_type = assembly_type(paths[0], script[1].decode())
        if script_type:
            metrics["knownVolumeType." + script_type] += 1
            if script_type not in {"Volume", "VolumeProfile"} and field.get(b"active", b"1") != b"0":
                metrics["enabledVolumeType." + script_type] += 1
        elif profile_field:
            metrics["volumeProfileFieldsWithUnverifiedType"] += 1


def audit(root):
    root=project_root(root)
    assets=root/"Assets"
    counts=Counter()
    asset_paths=[]
    guid_paths=defaultdict(list)
    input_issues=Counter()
    importer_meta = {}
    directories = [assets]
    while directories:
        directory = directories.pop()
        with os.scandir(directory) as stream:
            entries = list(stream)
        regular = set()
        subdirectories = set()
        for entry in entries:
            if entry.is_symlink():
                input_issues["symlinkSkipped"] += 1
            elif entry.is_dir(follow_symlinks=False):
                subdirectories.add(entry.name)
                directories.append(Path(entry.path))
            elif entry.is_file(follow_symlinks=False):
                regular.add(entry.name)
        for name in regular:
            path = directory / name
            ext = path.suffix.lower()
            if ext != ".meta":
                counts[ext if re.fullmatch(r"\.[a-z0-9_-]{1,32}", ext) else "(other)"] += 1
                if ext in TEXT_TYPES:
                    asset_paths.append(path)
                continue
            with path.open(encoding="utf-8-sig",errors="replace") as stream:
                metadata = stream.read(65536)
                match = GUID.search(metadata)
            target = path.with_suffix("")
            if not match:
                input_issues["invalidMetaHeader"] += 1
            elif target.name in regular:
                guid_paths[match[1].lower().encode()].append(target)
                importer_meta[target] = importer_ids(metadata, target.suffix.lower())
            elif target.name not in subdirectories:
                input_issues["orphanMetadata"] += 1
    refs=Counter()
    by_source = defaultdict(Counter)
    local_refs=Counter()
    external_refs=Counter()
    object_ids={}
    classes=Counter()
    formats=defaultdict(Counter)
    metric=Counter()
    vertex_formats=Counter()
    for path in asset_paths:
        with path.open("rb") as stream:
            if not stream.read(32).lstrip(b"\xef\xbb\xbf").startswith(b"%YAML"):
                formats[path.suffix.lower()]["binaryOrOther"]+=1
                continue
            stream.seek(0)
            raw=stream.read()
        headers=list(HEADER.finditer(raw))
        ids={m[2] for m in headers}
        object_ids[path]=ids
        formats[path.suffix.lower()]["UnityYAML"]+=1
        if len(ids)!=len(headers):
            input_issues["duplicateLocalFileIDs"]+=1
        if not headers:
            input_issues["textFilesWithoutObjectHeaders"]+=1
        for i,header in enumerate(headers):
            kind=CLASSES.get(int(header[1]),"OtherUnityClass")
            classes[kind]+=1
            assess(kind,raw[header.end():headers[i+1].start() if i+1<len(headers) else len(raw)],metric,vertex_formats,guid_paths)
        for file_id,guid in chain(REFERENCE.findall(raw), BLOCK_REFERENCE.findall(raw)):
            if file_id==b"0":
                local_refs["null"]+=1
            elif not guid or guid==b"0"*32:
                local_refs["localObject" if file_id in ids else "localUnresolved"]+=1
            elif guid.lower() in BUILTINS:
                local_refs["unityBuiltIn"]+=1
            else:
                pair = (guid.lower(),file_id)
                refs[pair] += 1
                by_source[pair][path.suffix.lower()] += 1
    unique=Counter()
    issue_types=defaultdict(Counter)
    for (guid,file_id),occurrences in refs.items():
        matches=guid_paths.get(guid,[])
        if not matches:
            status="guidMissingFromAssets"
        elif len(matches)>1:
            status="ambiguousGuid"
        else:
            path=matches[0]
            if path in object_ids:
                # A prefab asset-level reference can use the virtual main prefab object.
                is_prefab_asset=path.suffix.lower()==".prefab" and file_id==b"100100000"
                if file_id in object_ids[path] or is_prefab_asset:
                    status="textObjectVerified"
                elif file_id in importer_meta[path][0]:
                    status="importerIdDeclared"
                elif file_id == importer_meta[path][1]:
                    status="importerClassConventionMatched"
                else:
                    status="textFileIdMissing"
            else:
                declared, convention = importer_meta[path]
                if file_id in declared:
                    status="importerIdDeclared"
                elif file_id == convention:
                    status="importerClassConventionMatched"
                elif assembly_type(path, file_id.decode()):
                    status="renderPipelineScriptConventionMatched"
                else:
                    status="sourcePresentSubassetUnverified"
        if status in {"guidMissingFromAssets","ambiguousGuid","textFileIdMissing","sourcePresentSubassetUnverified"}:
            target = matches[0].suffix.lower() if len(matches)==1 else "(unresolved)"
            for origin,count in by_source[(guid,file_id)].items():
                issue_types[status][origin+" -> "+target] += count
        unique[status]+=1
        external_refs[status]+=occurrences
    input_issues["duplicateGUIDs"]=sum(len(matches)>1 for matches in guid_paths.values())
    return {"schemaVersion":1,"scope":"Assets; selected Unity text asset types; aggregate metadata only",
            "sourceFilesByExtension":dict(sorted(counts.items())),"scannedFileFormats":dict(sorted(formats.items())),
            "objectClasses":dict(sorted(classes.items())),"inputIssues":dict(input_issues),
            "references":{"localOccurrences":dict(local_refs),"externalOccurrences":dict(external_refs),
                          "uniqueExternalPairs":dict(unique),"unresolvedOccurrencesByType":dict(issue_types)},
            "structuralIndicators":dict(sorted(metric.items())),"activeVertexChannelFormats":dict(sorted(vertex_formats.items()))}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project",type=Path)
    parser.add_argument("--output",type=Path,help="Write aggregate JSON outside the source project")
    args=parser.parse_args()
    if args.output and args.output.resolve().is_relative_to(args.project.resolve()):
        parser.error("Audit output must be outside the source project")
    summary=json.dumps(audit(args.project),indent=2,sort_keys=True)+"\n"
    if args.output:
        with args.output.open("x",encoding="utf8") as output:
            output.write(summary)
    else:
        print(summary,end="")

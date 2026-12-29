"""Unity type identities for native render-pipeline Volume bindings."""
import re


CORE = "Unity.RenderPipelines.Core.Runtime"
URP = "Unity.RenderPipelines.Universal.Runtime"
# Unity MonoScript importer fileIDs for the public CLR classes in these assemblies.
# Values are signed little-endian Int32 IDs, scoped by the referenced assembly GUID.
ASSEMBLIES = {
    CORE: ("UnityEngine.Rendering", {"1520420858": "Volume", "250344640": "VolumeProfile"}),
    URP: ("UnityEngine.Rendering.Universal", {
        "464656391": "Bloom", "257616187": "ColorLookup", "-1728269046": "ColorAdjustments",
        "-1094021734": "WhiteBalance", "640956576": "Tonemapping", "565963466": "Vignette",
        "456897975": "ChromaticAberration", "-1562019045": "LensDistortion", "-534242816": "FilmGrain",
        "224828655": "MotionBlur", "-2085558323": "DepthOfField", "-1302714509": "PaniniProjection",
        "-1771661620": "SplitToning", "815276277": "ShadowsMidtonesHighlights", "1948069495": "ColorCurves",
        "-1142122322": "ChannelMixer", "282247082": "LiftGammaGain",
        "938447500": "UniversalAdditionalCameraData", "-1431003440": "UniversalAdditionalLightData",
    }),
}
IDENTIFIERS = {assembly + "::" + namespace + "." + kind: kind
               for assembly, (namespace, classes) in ASSEMBLIES.items() for kind in classes.values()}


BEAUTIFY = "Beautify.Universal"
BEAUTIFY_TYPES = {"-1065164590": "Beautify", "1553570274": "BeautifyRendererFeature"}
for _assembly in (URP, "Assembly-CSharp", "Beautify.Universal"):
    for _type in BEAUTIFY_TYPES.values():
        IDENTIFIERS[_assembly + "::" + BEAUTIFY + "." + _type] = _type


def assembly_type(path, file_id):
    # Some URP distributions embed the Beautify plug-in in the pipeline assembly.
    if path and path.suffix.lower() == ".dll" and path.stem in (URP, "Beautify.Universal"):
        kind = BEAUTIFY_TYPES.get(str(file_id))
        if kind:
            return kind
    if path and path.suffix.lower() == ".dll" and path.stem in ASSEMBLIES:
        return ASSEMBLIES[path.stem][1].get(str(file_id))
    return None


def volume_type(project, obj):
    identifier = obj.data.get("m_EditorClassIdentifier", "")
    if identifier:
        return IDENTIFIERS.get(identifier)
    ref = obj.data.get("m_Script", {})
    if not ref.get("guid") or ref["guid"].lower() not in project.paths:
        return None
    path = project.resolve(ref)
    kind = assembly_type(path, ref.get("fileID"))
    if kind or path.suffix.lower() != ".cs" or str(ref.get("fileID")) != "11500000":
        return kind
    for namespace, classes in [*ASSEMBLIES.values(), (BEAUTIFY, BEAUTIFY_TYPES)]:
        if path.stem in classes.values():
            source = project.read(path).decode("utf-8-sig", errors="replace")
            if (re.search(r"(?m)^\s*namespace\s+" + re.escape(namespace) + r"\s*[;{]", source)
                    and re.search(r"\bclass\s+" + re.escape(path.stem) + r"\b", source)):
                return path.stem
    return None

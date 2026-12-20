"""Trace the supplied Windows reference from saved tier through pipeline assets and camera observations."""

import argparse
import hashlib
import json
from pathlib import Path
import re

from .room_parity_audit import checked, pipelines, require


LOG_HASHES = {
    "reference-player-third.log": "54541c4aaca3a32648f135a93a010adedd705510372eaad5d9a45c331588c6b0",
    "reference-sky.log": "52e38afba24ff540baf9439f811c76201b0d0c7a534497fae0f6feb6710ed0cd",
}
CAMERA_SERIES = "ad1e97ab8748f3c5559e5af31c9d4e163d8debae238b378f34be7ac5223c3201"


def read_text(path, digest):
    checked(path, digest)
    return path.read_text(encoding="utf-8-sig")


def single(pattern, data):
    found = re.findall(pattern, data, re.MULTILINE)
    require(len(found) == 1, "Missing or ambiguous reference field: " + pattern)
    return found[0]


def verify_asset(source, guid):
    meta = source.with_suffix(source.suffix + ".meta")
    require(single(r"^guid: ([0-9a-f]{32})$", meta.read_text(encoding="utf-8-sig")) == guid,
            "Asset identifier mismatch: " + source.name)
    return source.read_text(encoding="utf-8-sig")


def camera_observations(log):
    """Keep one series. The same observations occur in two logs."""
    rows = [line for line in log.splitlines() if "camera.URP.antialiasing=" in line]
    require(rows, "Missing camera observations")
    observations = set()
    for row in rows:
        require(row.startswith("[REFERENCE_SKY] ") and " | camera=MainCamera forward=" in row,
                "Unexpected reference camera")
        fields = {}
        for term in row.split(" | "):
            key, _, value = term.partition("=")
            if key.startswith("camera.URP.") or key in ("_CameraDepthTexture", "_CameraOpaqueTexture"):
                require(key not in fields, "Ambiguous camera setting")
                fields[key] = value

        def extent(name):
            width, height = single(r" size=(\d+)x(\d+)$", fields.get(name, ""))
            require(int(width) > 0 and int(height) > 0, "Invalid camera texture extent")
            return int(width), int(height)

        require(fields.get("camera.URP.renderPostProcessing") == "True"
                and fields.get("camera.URP.renderType") == "Base"
                and fields.get("camera.URP.antialiasing") == "FastApproximateAntialiasing",
                "Unexpected post-processing state")
        observations.add((extent("_CameraDepthTexture"), extent("_CameraOpaqueTexture")))
    require(len(observations) == 1, "Mixed camera resolutions")
    (depth, opaque), = observations
    return dict(records=len(rows), sha256=hashlib.sha256("\n".join(rows).encode()).hexdigest(),
                camera="MainCamera", postProcessing=True, antialiasing="FastApproximateAntialiasing",
                depthSize=list(depth), opaqueSize=list(opaque), colorAttachmentSamples=None,
                frameGpuMilliseconds=None, tier=None, scalePercent=None)


def camera_series(logs):
    """Reject unrelated series instead of summing records from different captures."""
    require(logs, "No reference observations")
    a, *rest = [camera_observations(log) for log in logs]
    require(all(b == a for b in rest), "Unequal camera series")
    return {**a, "copies": len(logs)}


def profile_details(content, quality):
    # Use only splits for the configured cascade count. Unused URP fields are still serialized.
    values = {key: single(r"^  m_" + key + r": (.+)$", content)
              for key in ("ShadowCascadeCount", "CascadeBorder", "OpaqueDownsampling", "SoftShadowQuality",
                          "AdditionalLightsCookieResolution", "AdditionalLightsCookieFormat")}
    count = int(values["ShadowCascadeCount"])
    require(count in (1, 2, 4), "Unsupported cascade count")
    ends = []
    if count == 2:
        ends = [float(single(r"^  m_Cascade2Split: ([0-9.]+)$", content))]
    if count == 4:
        ends = list(map(float, single(r"^  m_Cascade4Split: \{x: ([0-9.]+), y: ([0-9.]+), z: ([0-9.]+)\}$",
                                      content)))
    require(all(a < b for a, b in zip([0., *ends], [*ends, 1.])), "Invalid URP split order")
    return dict(cascadeFractions=ends, cascadeBorder=float(values["CascadeBorder"]),
                genericAntialiasing=int(single(r"^    antiAliasing: (\d+)$", quality)),
                opaqueDownsampling=int(values["OpaqueDownsampling"]),
                softShadowQuality=int(values["SoftShadowQuality"]),
                cookieResolution=int(values["AdditionalLightsCookieResolution"]),
                cookieFormat=int(values["AdditionalLightsCookieFormat"]))


def camera_component(payload):
    require(isinstance(payload, list) and len(payload) == 1 and payload[0]["mimeType"] == "text/plain",
            "Missing camera component dump")
    envelope = json.loads(payload[0]["text"])
    obj = envelope["data"]
    require(envelope["success"] is True and obj["gameObjectName"] == "MainCamera", "Wrong recovered camera")

    def component(name):
        matches = [c["properties"] for c in obj["components"] if c["typeName"] == name]
        require(len(matches) == 1, "Missing or duplicated component")
        return matches[0]

    camera = component("UnityEngine.Camera")
    extra = component("UnityEngine.Rendering.Universal.UniversalAdditionalCameraData")
    require(camera["allowMSAA"] is True and extra["renderPostProcessing"] is True,
            "Recovery camera flags differ from the captured component")
    return dict(allowMSAA=True, postProcessing=True, antialiasingId=extra["antialiasing"],
                colorAttachmentSamples=None)


def renderer_features(assets, name, profile):
    root = assets / "MonoBehaviour"
    renderer_id = single(r"^  m_RendererDataList:\n  - \{fileID: 11400000, guid: (\w+), type: 2\}"
                         r"\n  m_DefaultRendererIndex: 0$", profile)
    renderer = verify_asset(root / f"URP-{name}-Renderer.asset", renderer_id)
    body = single(r"(?s)^  m_RendererFeatures:\n(.*?)^  m_RendererFeatureMap:", renderer)
    ids = re.findall(r"^  - \{fileID: 11400000, guid: (\w+), type: 2\}$", body, re.MULTILINE)
    require(len(ids) == len(body.splitlines()) == len(set(ids)), "Invalid renderer feature links")
    features = []
    for source in root.glob("FullScreenPassRendererFeature*.asset"):
        guid = single(r"^guid: (\w+)$", source.with_suffix(".asset.meta").read_text(encoding="utf-8-sig"))
        if guid not in ids:
            continue
        text = verify_asset(source, guid)
        material = single(r"^  passMaterial: \{fileID: 2100000, guid: (\w+), type: 2\}$", text)
        choices = {"59ce2195e5a569248a333806cd2ae9ce": "PostEffect_flear",
                   "9d8cb9a5263d6d74a8870abb35e7922c": "PostEffect_para"}
        require(material in choices, "Unexpected full-screen material")
        mat = verify_asset(assets / "Material" / (choices[material] + ".mat"), material)
        require(single(r"^  m_Name: (.+)$", mat) == choices[material], "Wrong post material")
        require(single(r"^  m_Active: (\d+)$", text) == "1", "Inactive reference feature")
        features.append(dict(index=ids.index(guid), injectionPoint=int(single(r"^  injectionPoint: (\d+)$", text)),
                             material=choices[material], enabledInAsset=True, executedInFrame=None))
    ordered = sorted(features, key=lambda f: f["index"])
    expected = [("PostEffect_flear", 600)] if name == "Performant" else [
        ("PostEffect_flear", 450), ("PostEffect_para", 600)]
    require([(f["material"], f["injectionPoint"]) for f in ordered] == expected
            and len(set(f["index"] for f in ordered)) == len(ordered), "Wrong post feature order")
    return dict(rendererGuid=renderer_id, registeredFeatures=len(ids), fullScreen=ordered)


def inspect_reference(recovery):
    project = recovery / "UnityProject/ExportedProject"
    assets = project / "Assets"
    scripts = assets / "Scripts/Assembly-CSharp/Bulbul"
    evidence = recovery / "Evidence"
    profiles = pipelines(recovery)
    quality = (project / "ProjectSettings/QualitySettings.asset").read_text(encoding="utf-8-sig")
    sections = quality.split("\n    name: ")[1:]
    levels = read_text(scripts / "GraphicQualityLevel.cs",
                       "9a7f10d879cf2c181b16b664ea1d8d0a9be60f7afdf232a94728e044566cac71")
    service = read_text(scripts / "SettingService.cs",
                        "8b3019e51eb2bf85462e4c7e39ceaac3679a9e64d4ccf28da4dc474c488d00bb")
    require("QualitySettings.SetQualityLevel((int)quality);" in service and "ApplyRenderScale(renderScale);" in service,
            "Missing project tier mapping")
    defaults = read_text(scripts / "MyDefine.cs",
                         "2be3c3b79e2b99683a84160fc5d4921cc811f95cd2bea58a4b7ab4491fdf823b")
    for idx, (tier, section, entry) in enumerate(zip(("Low", "Medium", "High"), sections, profiles.items(), strict=True)):
        name, details = entry
        require(single(r"^\s*" + tier + r" = (\d+),?$", levels) == str(idx), "Tier index mismatch")
        content = verify_asset(assets / "MonoBehaviour" / f"PC_URP-{name}.asset", details["guid"])
        details.update(profile_details(content, section), tier=idx,
                       renderer=renderer_features(assets, name, content))
    initial = {}
    for platform, suffix in (("desktop", ""), ("mobile", "Mobile")):
        initial[platform] = dict(
            tier=single(r"InitGraphicQuality" + suffix + r" = GraphicQualityLevel\.(\w+);", defaults),
            scalePercent=int(single(r"InitRenderScale" + suffix + r" = (\d+);", defaults)))
    manifest = json.loads(read_text(evidence / "OriginalGameCapture/capture-manifest.json",
                                    "8e712ff364da9794354ced58a067e8c8506b0c0d6c3b8e58ace893c5b6afd9da"))
    capture = {key: manifest[key] for key in ("configuredResolution", "quality", "renderScale")}
    camera = camera_component(json.loads(read_text(evidence / "mcp-main-camera-components.json",
                                                   "cec42baeca8080322173d573c623fadf44de428cc61275f1ab2d5e9eb694e804")))
    logs = [read_text(recovery / "ReferenceProbe" / name, digest) for name, digest in LOG_HASHES.items()]
    observed = camera_series(logs)
    require(observed["sha256"] == CAMERA_SERIES and observed["records"] == 326, "Camera series changed")
    return dict(profiles=profiles, projectDefaults=initial, windowCapture=capture, recoveryCamera=camera,
                cameraObservations=observed, simultaneousPostAndMultisampleConfirmed=False,
                equivalentPerformanceConfirmed=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--recovery", type=Path, required=True)
    print(json.dumps(inspect_reference(parser.parse_args().recovery), indent=2, ensure_ascii=False))

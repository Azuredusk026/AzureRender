#include "AzureRenderApp.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/ColorGradingLut.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "runtime/LevelRenderSettings.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace azurerender::internal;

namespace {

std::string nprDetailFields(const AssetMaterial& material) {
    if (material.angelRing) {
        const auto& p = *material.angelRing;
        return ", \"angelRing\": " + nlohmann::json{
            {"schemaVersion",1},{"strength",p.strength},{"width",p.width},
            {"elevation",p.elevation},{"anisotropy",p.anisotropy},{"color",p.color}}.dump();
    }
    if (material.softShadow) {
        const auto& p = *material.softShadow;
        return ", \"softShadow\": " + nlohmann::json{
            {"schemaVersion",1},{"strength",p.strength},{"width",p.width},
            {"threshold",p.threshold},{"occlusion",p.occlusion},{"color",p.color}}.dump();
    }
    return {};
}

template<class T> void writeReferencePlane(const std::filesystem::path& path,const std::vector<T>& data){
    std::ofstream output(path,std::ios::binary);
    output.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()*sizeof(data.front())));
    output.close();
    if(!output)throw std::runtime_error("Failed to write scene reference attachment: "+path.u8string());
}

std::string fnv1a64Hex(const std::string& value) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : value) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0') << std::setw(16) << hash;
    return output.str();
}

std::string fnv1a64FileHex(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Failed to hash file: " + path.u8string());
    }
    std::uint64_t hash = 14695981039346656037ULL;
    std::array<char, 4096> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        for (std::streamsize index = 0; index < count; ++index) {
            hash ^= static_cast<unsigned char>(
                buffer[static_cast<std::size_t>(index)]);
            hash *= 1099511628211ULL;
        }
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0') << std::setw(16) << hash;
    return output.str();
}

}  // namespace

void AzureRenderApp::writeCaptureManifest(
    const std::uint64_t renderedFrames) const {
    const auto outputPath = captureReplay_.manifestPath();
    std::ostringstream output;
    constexpr std::array<const char*, 5> kDiagnosticNames = {
        "beauty",
        "world-normal",
        "internal-outline",
        "shadow-map",
        "depth",
    };
    const std::filesystem::path rampProfilePath = resourceLocator_.rampProfile();
    const std::filesystem::path rampAtlasPath = resourceLocator_.rampAtlas();
    const std::string rampProfileHash = fnv1a64FileHex(rampProfilePath);
    const std::string rampAtlasHash = fnv1a64FileHex(rampAtlasPath);
    const auto& gradeLut=effectiveRenderSettings_.grade.lut;
    const auto gradeLutPath=gradeLut.resolvedAsset.empty()?std::filesystem::u8path(gradeLut.asset):gradeLut.resolvedAsset;
    const std::string gradeLutHash=gradeLut.asset.empty()?std::string{}:fnv1a64FileHex(gradeLutPath);
    const auto& captureCamera=effectiveRenderSettings_.cameraView;
    const float captureNear=captureCamera?captureCamera->nearPlane:effectiveRenderSettings_.cameraNear;
    const float captureFar=captureCamera?captureCamera->farPlane:effectiveRenderSettings_.cameraFar;
    nlohmann::json cameraLens=nullptr;
    const nlohmann::json cameraUp=captureCamera?nlohmann::json(captureCamera->up):nlohmann::json(nullptr);
    nlohmann::json cameraPose=nullptr;
    if(captureCamera){
        const bool orthographic=captureCamera->projection==azurerender::CameraProjectionKind::Orthographic;
        cameraLens={{"schemaVersion",1},{"projection",orthographic?"orthographic":"perspective"},
            {"nearPlane",captureNear},{"farPlane",captureFar},
            {"offsetNdc",{captureCamera->projectionOffsetX,captureCamera->projectionOffsetY}}};
        cameraPose={{"position",captureCamera->position},{"target",captureCamera->target},{"up",captureCamera->up}};
        if(orthographic)cameraLens["orthographicHeight"]=captureCamera->orthoHeight;
        else cameraLens["verticalFovRadians"]=captureCamera->fov;
    }
    std::ostringstream qaState;
    qaState
        << resolvedAssetPath_ << '|'
        << qa_.camera.name << '|'
        << qa_.light.name << '|'
        << runOptions_.qaLightScan << '|'
        << runOptions_.qaAnimation << '|'
        << qa_.effect.name << '|'
        << qa_.state << '|'
        << qa_.isolationName() << '|'
        << renderSettings_.diagnosticView << '|'
        << runOptions_.qaDisableFaceCulling << '|'
        << runOptions_.qaDisableDepthTest << '|'
        << captureNear << '|'
        << captureFar << '|'
        << effectiveRenderSettings_.shadowDistance << '|'
        << qa_.view.shaderMode << '|'
        << qa_.effect.mode << '|'
        << qa_.effectEnabled() << '|'
        << renderSettings_.showcasePreset << '|'
        << rotationAngle_ << '|'
        << cameraPosition_[0] << ',' << cameraPosition_[1] << ','
        << cameraPosition_[2] << '|'
        << cameraTarget_[0] << ',' << cameraTarget_[1] << ','
        << cameraTarget_[2] << '|'
        << renderSettings_.stylizedLightingEnabled << '|'
        << renderSettings_.innerOutlineEnabled << '|'
        << azurerender::RenderSettings::kSchemaVersion << '|'
        << azurerender::ShadowSettings::kSchemaVersion << '|'
        << renderSettings_.shadow.maximumFilterRadiusTexels << '|'
        << azurerender::FaceSdfSettings::kSchemaVersion << '|'
        << renderSettings_.faceSdf.enabled << '|'
        << renderSettings_.faceSdf.mirrorHorizontal << '|'
        << renderSettings_.faceSdf.threshold << '|'
        << renderSettings_.faceSdf.softness << '|'
        << renderSettings_.faceSdf.noseShadowStrength << '|'
        << renderSettings_.faceSdf.jawShadowStrength << '|';
    for (const float channel : renderSettings_.faceSdf.shadowColor) {
        qaState << channel << ',';
    }
    qaState
        << '|' << azurerender::BloomSettings::kSchemaVersion
        << '|' << effectiveRenderSettings_.bloom.enabled
        << '|' << effectiveRenderSettings_.bloom.threshold
        << '|' << effectiveRenderSettings_.bloom.strength;
    const auto& bloom = effectiveRenderSettings_.bloom;
    const auto& grade = effectiveRenderSettings_.grade;
    const auto& lens = effectiveRenderSettings_.lens;
    if (lens.active())
        qaState << "|screenLens|" << lens.rain << '|' << lens.ripple << '|' << lens.radius << '|'
                << lens.focus << '|' << lens.range << '|' << lens.weatherFirst;
    if (grade.lift != std::array<float, 3>{} || grade.gamma != std::array<float, 3>{1.F, 1.F, 1.F}) {
        qaState << "|liftGamma";
        for (const float channel : grade.lift) qaState << '|' << channel;
        for (const float channel : grade.gamma) qaState << '|' << channel;
    }
    if (bloom.softKnee != 0.F || bloom.scatter)
        qaState << "|bloomShape|" << bloom.softKnee << '|' << bloom.scatter.value_or(-1.F);
    if (bloomPyramid_ && bloomPyramid_->wide()) qaState << "|wideBloom|" << bloomAppliedLevels_;
    if (grade.toneCurve != azurerender::ToneCurve::Aces || grade.lutContribution != 1.F ||
        grade.whiteBalance != std::array<float, 2>{})
        qaState << "|displayTransform|" << static_cast<unsigned>(grade.toneCurve) << '|'
                << grade.whiteBalance[0] << '|' << grade.whiteBalance[1] << '|' << grade.lutContribution;
    qaState
        << '|' << azurerender::OutlineSettings::kSchemaVersion
        << '|' << renderSettings_.outline.strength
        << '|' << renderSettings_.outline.depthThreshold
        << '|' << renderSettings_.outline.normalThreshold;
    for (const float channel : renderSettings_.outline.color) {
        qaState << '|' << channel;
    }
    qaState
        << '|' << azurerender::GradeSettings::kSchemaVersion
        << '|' << effectiveRenderSettings_.grade.exposureEv
        << '|' << effectiveRenderSettings_.grade.saturation
        << '|' << effectiveRenderSettings_.grade.contrast
        << '|' << effectiveRenderSettings_.grade.toneMappingEnabled
        << '|' << gradeLut.asset << '|' << gradeLut.exposureMultiplier << '|' << gradeLutHash;
    if (effectiveRenderSettings_.grade.vibrance != 0.F)
        qaState << "|vibrance|" << effectiveRenderSettings_.grade.vibrance;
    const auto& dispersion = effectiveRenderSettings_.grade.lensDispersion;
    if (dispersion != std::array<float, 2>{})
        qaState << "|lensDispersion|" << dispersion[0] << '|' << dispersion[1];
    const auto& jitter = effectiveRenderSettings_.grade.sourceJitterPixels;
    if (jitter != std::array<float, 2>{})
        qaState << "|sourceJitterPixels|" << jitter[0] << '|' << jitter[1];
    for (const float channel : effectiveRenderSettings_.grade.tint) {
        qaState << '|' << channel;
    }
    qaState << '|' << azurerender::encodeNprLighting(renderSettings_.nprLighting).dump();
    if(effectiveRenderSettings_.cameraView){const auto& camera=*effectiveRenderSettings_.cameraView;
        if(camera.projectionOffsetX!=0||camera.projectionOffsetY!=0)
            qaState<<"|camera-projection-v2|"<<camera.projectionOffsetX<<'|'<<camera.projectionOffsetY;}
    qaState<<"|camera-lens-v1|"<<cameraLens.dump();
    qaState<<"|camera-pose-v1|"<<cameraPose.dump();
    qaState
        << '|'
        << rampProfileHash << '|'
        << rampAtlasHash;
    const azurerender::RendererSceneState* sceneState =
        sceneRenderer_ != nullptr ? sceneRenderer_->sceneState() : nullptr;
    const LoadedAsset* sceneAsset =
        sceneState != nullptr ? sceneState->asset : nullptr;
    if (sceneAsset != nullptr) {
        for (const AssetMaterial& material : sceneAsset->materials) {
            qaState
                << '|' << material.name
                << ':' << static_cast<std::uint32_t>(material.materialClass)
                << ':' << material.materialFeatures
                << ':' << material.materialProfileVersion
                << ':' << material.materialProfileExplicit
                << ':' << material.doubleSided
                << ':' << material.emissiveStrength
                << ':' << material.radianceScale
                << nprDetailFields(material)
                << ':' << static_cast<unsigned>(material.displayTransform);
            for (const float parameter : material.styleParameters) {
            qaState << ':' << parameter;
        }
        for (const float parameter : material.featureParameters) {
            qaState << ':' << parameter;
        }
        }
    }
    if (qa_.showcase) qaState << "|showcase";
    const auto& fractions = effectiveRenderSettings_.shadow.cascadeFractions;
    const auto fractionReport = fractions.empty() ? std::string{} :
        azurerender::encodeShadowCascadeFractions(fractions).dump();
    if (!fractionReport.empty()) qaState << "|shadowCascadeFractions=" << fractionReport;
    const bool edgeAfterResolve = effectiveRenderSettings_.msaaEdgeFilter && sceneMultisampling_
        && effectiveRenderSettings_.antiAliasing == 4 && !qa_.showcase && !effectiveRenderSettings_.diagnosticView;
    if (edgeAfterResolve) qaState << "|msaaEdgeFilter=1";
    const auto kernel = static_cast<std::uint32_t>(mainLightShadow_.filter);
    if (kernel != 0) qaState << "|mainLightShadowFilter=" << kernel;
    const std::string qaStateHash = fnv1a64Hex(qaState.str());
    output
        << "{\n"
        << "  \"format\": \"Afterglow PNG sequence v1\",\n"
        << "  \"asset\": " << std::quoted(resolvedAssetPath_) << ",\n"
        << "  \"gpu\": " << std::quoted(gpu_.info().selectedGpuName) << ",\n"
        << "  \"width\": " << runOptions_.width << ",\n"
        << "  \"height\": " << runOptions_.height << ",\n"
        << "  \"fps\": " << runOptions_.captureFps << ",\n"
        << "  \"capturedFrames\": " << captureReplay_.captured() << ",\n"
        << "  \"renderedFrames\": " << renderedFrames << ",\n"
        << "  \"durationSeconds\": "
        << static_cast<double>(captureReplay_.captured())
               / static_cast<double>(runOptions_.captureFps)
        << ",\n"
        << "  \"portfolioMode\": "
        << (runOptions_.portfolioMode ? "true" : "false") << ",\n"
        << "  \"diagnosticView\": "
        << std::quoted(kDiagnosticNames[renderSettings_.diagnosticView]) << ",\n"
        << "  \"stylizedLighting\": "
        << (renderSettings_.stylizedLightingEnabled ? "true" : "false") << ",\n"
        << "  \"internalOutline\": "
        << (renderSettings_.innerOutlineEnabled ? "true" : "false") << ",\n"
        << "  \"renderSettingsVersion\": "
        << azurerender::RenderSettings::kSchemaVersion << ",\n"
        << "  \"shadowSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::ShadowSettings::kSchemaVersion << ",\n"
        << "    \"maximumFilterRadiusTexels\": "
        << renderSettings_.shadow.maximumFilterRadiusTexels << "\n"
        << "  },\n"
        << "  \"faceSdfSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::FaceSdfSettings::kSchemaVersion << ",\n"
        << "    \"enabled\": "
        << (renderSettings_.faceSdf.enabled ? "true" : "false") << ",\n"
        << "    \"mirrorHorizontal\": "
        << (renderSettings_.faceSdf.mirrorHorizontal ? "true" : "false")
        << ",\n"
        << "    \"threshold\": " << renderSettings_.faceSdf.threshold
        << ",\n"
        << "    \"softness\": " << renderSettings_.faceSdf.softness
        << ",\n"
        << "    \"noseShadowStrength\": "
        << renderSettings_.faceSdf.noseShadowStrength << ",\n"
        << "    \"jawShadowStrength\": "
        << renderSettings_.faceSdf.jawShadowStrength << ",\n"
        << "    \"shadowColor\": ["
        << renderSettings_.faceSdf.shadowColor[0] << ", "
        << renderSettings_.faceSdf.shadowColor[1] << ", "
        << renderSettings_.faceSdf.shadowColor[2] << ", "
        << renderSettings_.faceSdf.shadowColor[3] << "]\n"
        << "  },\n"
        << "  \"bloomSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::BloomSettings::kSchemaVersion << ",\n"
        << "    \"enabled\": "
        << (effectiveRenderSettings_.bloom.enabled ? "true" : "false") << ",\n"
        << "    \"threshold\": " << effectiveRenderSettings_.bloom.threshold << ",\n"
        << "    \"strength\": " << effectiveRenderSettings_.bloom.strength << ",\n"
        << "    \"softKnee\": " << bloom.softKnee << ",\n"
        << "    \"wide\": " << (bloomPyramid_ && bloomPyramid_->wide() ? "true" : "false") << ",\n"
        << "    \"levels\": " << bloomAppliedLevels_ << ",\n"
        << "    \"scatter\": " << bloom.scatter.value_or(bloomPyramid_ ? bloomSpread_ / 255.F : .6F) << "\n"
        << "  },\n"
        << "  \"outlineSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::OutlineSettings::kSchemaVersion << ",\n"
        << "    \"strength\": " << renderSettings_.outline.strength << ",\n"
        << "    \"depthThreshold\": "
        << renderSettings_.outline.depthThreshold << ",\n"
        << "    \"normalThreshold\": "
        << renderSettings_.outline.normalThreshold << ",\n"
        << "    \"color\": ["
        << renderSettings_.outline.color[0] << ", "
        << renderSettings_.outline.color[1] << ", "
        << renderSettings_.outline.color[2] << "]\n"
        << "  },\n"
        << "  \"screenLens\": {\n"
        << "    \"rain\": " << lens.rain << ", \"ripple\": " << lens.ripple << ",\n"
        << "    \"radius\": " << lens.radius << ", \"focus\": " << lens.focus << ", \"range\": " << lens.range << ",\n"
        << "    \"weatherFirst\": " << (lens.weatherFirst ? "true" : "false") << "\n"
        << "  },\n"
        << "  \"gradeSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::GradeSettings::kSchemaVersion << ",\n"
        << "    \"exposureEv\": " << effectiveRenderSettings_.grade.exposureEv << ",\n"
        << "    \"saturation\": " << effectiveRenderSettings_.grade.saturation << ",\n"
        << "    \"vibrance\": " << effectiveRenderSettings_.grade.vibrance << ",\n"
        << "    \"contrast\": " << effectiveRenderSettings_.grade.contrast << ",\n"
        << "    \"toneCurve\": \"" << (grade.toneCurve == azurerender::ToneCurve::Neutral ? "neutral" : "aces") << "\",\n"
        << "    \"whiteBalance\": [" << grade.whiteBalance[0] << ", " << grade.whiteBalance[1] << "],\n"
        << "    \"lutContribution\": " << grade.lutContribution << ",\n"
        << "    \"lift\": [" << grade.lift[0] << ", " << grade.lift[1] << ", " << grade.lift[2] << "],\n"
        << "    \"gamma\": [" << grade.gamma[0] << ", " << grade.gamma[1] << ", " << grade.gamma[2] << "],\n"
        << "    \"tint\": ["
        << effectiveRenderSettings_.grade.tint[0] << ", "
        << effectiveRenderSettings_.grade.tint[1] << ", "
        << effectiveRenderSettings_.grade.tint[2] << "],\n"
        << "    \"lensDispersion\": [" << dispersion[0] << ", " << dispersion[1] << "],\n"
        << "    \"sourceJitterPixels\": [" << jitter[0] << ", " << jitter[1] << "],\n"
        << "    \"toneMappingEnabled\": "
        << (effectiveRenderSettings_.grade.toneMappingEnabled ? "true" : "false") << ",\n"
        << "    \"lut\": {\n"
        << "      \"schemaVersion\": " << azurerender::ColorGradingLutSettings::kSchemaVersion << ",\n"
        << "      \"asset\": " << std::quoted(gradeLut.asset) << ",\n"
        << "      \"exposureMultiplier\": " << gradeLut.exposureMultiplier << ",\n"
        << "      \"dimension\": " << (gradeLut.asset.empty()?0:displayBindings_->lut().dimension()) << ",\n"
        << "      \"inputDomain\": " << std::quoted(gradeLut.asset.empty()?"linear":
            (displayBindings_->lut().inputDomain()==azurerender::ColorGradingInputDomain::Linear?"linear":"logc3-full-log")) << ",\n"
        << "      \"outputDomain\": \"linear\",\n"
        << "      \"fingerprintAlgorithm\": \"FNV-1a-64\",\n"
        << "      \"fingerprint\": " << std::quoted(gradeLutHash) << "\n"
        << "    }\n"
        << "  },\n"
        << "  \"hudEnabled\": "
        << (hudEnabled_ ? "true" : "false") << ",\n"
        << "  \"cameraProjection\": {\"schemaVersion\": " << azurerender::CameraViewDescriptor::kLayoutVersion
        << ", \"offsetNdc\": [" << (effectiveRenderSettings_.cameraView?effectiveRenderSettings_.cameraView->projectionOffsetX:0)
        << ", " << (effectiveRenderSettings_.cameraView?effectiveRenderSettings_.cameraView->projectionOffsetY:0) << "]},\n"
        << "  \"cameraLens\": " << cameraLens.dump() << ",\n"
        << "  \"cameraUp\": " << cameraUp.dump() << ",\n"
        << "  \"qaHarnessVersion\": \"CQ-0-v1\",\n"
        << "  \"qaHarnessEnabled\": "
        << (qa_.enabled ? "true" : "false") << ",\n"
        << "  \"qaCamera\": " << std::quoted(qa_.camera.name) << ",\n"
        << "  \"qaLight\": " << std::quoted(qa_.light.name) << ",\n"
        << "  \"qaLightScan\": " << (runOptions_.qaLightScan ? "true" : "false") << ",\n"
        << "  \"qaAnimation\": " << (runOptions_.qaAnimation ? "true" : "false") << ",\n"
        << "  \"sceneWorldCoordinates\": " << (runOptions_.sceneDocument.has_value() || runOptions_.editorSession != nullptr ? "true" : "false") << ",\n"
        << "  \"qaEffect\": " << std::quoted(qa_.effect.name) << ",\n"
        << "  \"qaEffectState\": "
        << std::quoted(qa_.state) << ",\n"
        << "  \"qaIsolation\": "
        << std::quoted(qa_.isolationName()) << ",\n"
        << "  \"qaExposureEv\": " << qa_.exposureEv << ",\n"
        << "  \"qaPresentation\": \"" << (qa_.showcase ? "showcase" : "component") << "\",\n"
        << "  \"qaDisableFaceCulling\": " << (runOptions_.qaDisableFaceCulling ? "true" : "false") << ",\n"
        << "  \"qaDisableDepthTest\": " << (runOptions_.qaDisableDepthTest ? "true" : "false") << ",\n"
        << "  \"cameraNear\": " << captureNear << ",\n"
        << "  \"cameraFar\": " << captureFar << ",\n"
        << "  \"antiAliasing\": " << effectiveRenderSettings_.antiAliasing << ",\n"
        << (edgeAfterResolve ? "  \"msaaEdgeFilter\": true,\n" : "")
        << "  \"nprLighting\": " << azurerender::encodeNprLighting(renderSettings_.nprLighting).dump() << ",\n"
        << "  \"antiAliasingPipeline\": " << std::quoted(qa_.showcase?"showcase-spatial-v1":sceneMultisampling_?"native-hdr-multisample-v1":temporalReconstruction_&&sceneRenderer_&&sceneRenderer_->capabilities().supportsMotionVectors?"native-hdr-temporal-v4":"linear-display-spatial-v1") << ",\n"
        << "  \"rasterizationSamples\": " << (sceneMultisampling_?static_cast<unsigned>(sceneMultisampling_->samples()):1U) << ",\n"
        << "  \"multisampleRequested\": " << (multisampleRequested_?"true":"false") << ",\n"
        << "  \"requestedRasterizationSamples\": " << (multisampleRequested_?engineSettings_->get("render.msaaSamples").get<int>():1) << ",\n"
        << "  \"multisampleSourceSlots\": " << (sceneMultisampling_?kMaxFramesInFlight:0) << ",\n"
        << "  \"sceneAttachmentFormats\": [" << kHdrSceneColorFormat << "," << depthFormat_ << "," << normalFormat_ << "],\n"
        << "  \"multisampleBytes\": " << (sceneMultisampling_?sceneMultisampling_->byteSize():0) << ",\n"
        << "  \"multisampleAllocatedBytes\": " << (sceneMultisampling_?sceneMultisampling_->allocatedByteSize():0) << ",\n"
        << "  \"multisampleFallback\": " << std::quoted(multisampleFallback_) << ",\n"
        << "  \"temporalRequested\": " << (temporalRequested_?"true":"false") << ",\n"
        << "  \"temporalHistorySubmission\": " << (temporalReconstruction_?temporalReconstruction_->historySubmission():0) << ",\n"
        << "  \"temporalBytes\": " << (temporalReconstruction_?temporalReconstruction_->byteSize()+(sharedMotion_?sharedMotion_->byteSize():0):0) << ",\n"
        << "  \"temporalHistoryBytes\": " << (temporalReconstruction_?temporalReconstruction_->byteSize():0) << ",\n"
        << "  \"temporalDisplayMaskFormat\": \"R16G16_SFLOAT\",\n"
        << "  \"temporalDisplayMaskBytes\": " << (temporalReconstruction_?temporalReconstruction_->displayMaskByteSize():0) << ",\n"
        << "  \"motionBytes\": " << (sharedMotion_?sharedMotion_->byteSize():0) << ",\n"
        << "  \"temporalMotionShared\": " << (temporalReconstruction_&&sharedMotion_&& &temporalReconstruction_->motion()==sharedMotion_.get()?"true":"false") << ",\n"
        << "  \"temporalFallback\": " << std::quoted(temporalFallback_) << ",\n"
        << "  \"sceneRenderWidth\": " << sceneRenderExtent_.width << ",\n"
        << "  \"sceneRenderHeight\": " << sceneRenderExtent_.height << ",\n"
        << "  \"sceneDisplayMaskFormat\": \"R8_UNORM\",\n"
        << "  \"sceneDisplayMaskImages\": " << (sceneTargets_ ? sceneTargets_->size() : 0) << ",\n"
        << "  \"sceneDisplayMaskBytes\": " << std::uint64_t(sceneRenderExtent_.width)*sceneRenderExtent_.height*(sceneTargets_ ? sceneTargets_->size() : 0) << ",\n"
        << "  \"shadowDistance\": " << effectiveRenderSettings_.shadowDistance << ",\n"
        << (fractionReport.empty() ? std::string{} : "  \"shadowCascadeFractions\": " + fractionReport + ",\n")
        << "  \"mainLightShadowFilter\": " << azurerender::mainLightShadowFilterReport(mainLightShadow_).dump()
        << ",\n"
        << "  \"qaStateHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"qaStateFingerprintVersion\": 4,\n"
        << "  \"qaStateHash\": " << std::quoted(qaStateHash) << ",\n"
        << "  \"toonRampFormat\": \"AzureRender Toon Ramp Profiles v1\",\n"
        << "  \"toonRampVersion\": 1,\n"
        << "  \"toonRampClassCount\": 10,\n"
        << "  \"toonRampProfile\": "
        << std::quoted(rampProfilePath.u8string()) << ",\n"
        << "  \"toonRampProfileHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"toonRampProfileHash\": "
        << std::quoted(rampProfileHash) << ",\n"
        << "  \"toonRampAtlas\": "
        << std::quoted(rampAtlasPath.u8string()) << ",\n"
        << "  \"toonRampAtlasHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"toonRampAtlasHash\": "
        << std::quoted(rampAtlasHash) << ",\n"
        << "  \"qaCameraPosition\": ["
        << cameraPosition_[0] << ", " << cameraPosition_[1] << ", "
        << cameraPosition_[2] << "],\n"
        << "  \"qaCameraTarget\": ["
        << cameraTarget_[0] << ", " << cameraTarget_[1] << ", "
        << cameraTarget_[2] << "],\n"
        << "  \"qaModelRotationRadians\": " << rotationAngle_ << ",\n"
        << "  \"qaShowcasePreset\": " << renderSettings_.showcasePreset << ",\n"
        << "  \"showcasePresetVersion\": "
        << azurerender::kShowcasePresetVersion << ",\n"
        << "  \"showcasePresetName\": "
        << std::quoted(std::string(azurerender::showcasePresetName(
               renderSettings_.showcasePreset))) << ",\n"
        << "  \"materialProfileSchemaVersion\": 1,\n"
        << "  \"materialInventory\": [\n";
    if (sceneAsset != nullptr) {
        for (std::size_t index = 0; index < sceneAsset->materials.size();
             ++index) {
            const AssetMaterial& material = sceneAsset->materials[index];
            std::size_t primitiveCount = 0;
            for (const AssetPrimitive& primitive : sceneAsset->primitives) {
                if (primitive.materialIndex == index) {
                    ++primitiveCount;
                }
            }
            output
                << "    {\"index\": " << index
                << ", \"name\": " << std::quoted(material.name)
                << ", \"class\": "
                << std::quoted(assetMaterialClassName(material.materialClass))
                << ", \"features\": " << material.materialFeatures
                << ", \"profileVersion\": "
                << material.materialProfileVersion
                << ", \"emissiveStrength\": "
                << material.emissiveStrength
                << ", \"radianceScale\": " << material.radianceScale
                << nprDetailFields(material)
                << ", \"displayTransform\": " << std::quoted(azurerender::materialDisplayTransformName(material.displayTransform))
                << ", \"styleParameters\": ["
                << material.styleParameters[0] << ", "
                << material.styleParameters[1] << ", "
                << material.styleParameters[2] << ", "
                << material.styleParameters[3] << "]"
                << ", \"featureParameters\": ["
                << material.featureParameters[0] << ", "
                << material.featureParameters[1] << ", "
                << material.featureParameters[2] << ", "
                << material.featureParameters[3] << "]"
                << ", \"profileSource\": "
                << std::quoted(
                    material.materialProfileExplicit
                        ? "asset-extras"
                        : "fallback/inferred")
                << ", \"primitiveCount\": " << primitiveCount << "}"
                << (index + 1 < sceneAsset->materials.size() ? "," : "")
                << '\n';
        }
    }
    output
        << "  ],\n"
        << "  \"technicalSequence\": "
        << (runOptions_.technicalSequence ? "true" : "false");
    if (runOptions_.technicalSequence) {
        const azurerender::TechnicalSequence sequence(runOptions_.captureFrameLimit, runOptions_.captureFps);
        const auto& chapters = azurerender::kTechnicalChapters;
        output
            << ",\n  \"technicalFadeFrames\": "
            << sequence.fadeFrames
            << ",\n  \"technicalTitleFrames\": "
            << sequence.titleFrames
            << ",\n  \"technicalChapters\": [\n";
        for (std::size_t chapter = 0;
             chapter < chapters.size();
             ++chapter) {
            output
                << "    {\"name\": "
                << std::quoted(chapters[chapter].key)
                << ", \"startFrame\": "
                << chapter * sequence.chapterFrames
                << ", \"endFrameExclusive\": "
                << (chapter + 1) * sequence.chapterFrames
                << "}"
                << (chapter + 1 < chapters.size() ? "," : "")
                << '\n';
        }
        output << "  ],\n";
    } else {
        output << ",\n";
    }
    if (sceneRenderer_ != nullptr) {
        if(const auto depth=sceneRenderer_->readReferenceSceneDepth()){
            const auto pixels=std::size_t(depth->extent.width)*depth->extent.height;
            if(!pixels||depth->rasterDepth.size()!=pixels||depth->hardwareDepth.size()!=pixels)
                throw std::runtime_error("Invalid scene reference depth capture dimensions");
            constexpr auto rasterName="reference-depth-r32.bin";
            constexpr auto hardwareName="reference-depth-d32.bin";
            writeReferencePlane(outputPath.parent_path()/rasterName,depth->rasterDepth);
            writeReferencePlane(outputPath.parent_path()/hardwareName,depth->hardwareDepth);
            output << "  \"referenceSceneDepth\": {\"width\": " << depth->extent.width
                   << ", \"height\": " << depth->extent.height << ", \"submission\": " << depth->submission
                   << ", \"rowOrigin\": \"bottom-left\""
                   << ", \"raster\": " << std::quoted(rasterName) << ", \"hardware\": " << std::quoted(hardwareName);
            if(!depth->packedNormals.empty()||!depth->objectIds.empty()){
                if(depth->packedNormals.size()!=pixels||depth->objectIds.size()!=pixels)
                    throw std::runtime_error("Invalid scene reference visibility input dimensions");
                constexpr auto normalName="reference-normals-a2b10g10r10.bin";
                constexpr auto objectIdName="reference-object-ids-r8.bin";
                writeReferencePlane(outputPath.parent_path()/normalName,depth->packedNormals);
                writeReferencePlane(outputPath.parent_path()/objectIdName,depth->objectIds);
                output << ", \"normalFrame\": \"reference\", \"packedNormals\": " << std::quoted(normalName)
                       << ", \"objectIds\": " << std::quoted(objectIdName);
            }
            if(!depth->objectVisibility.empty()){
                if(depth->objectVisibility.size()!=pixels||depth->objectIds.size()!=pixels)
                    throw std::runtime_error("Invalid scene reference object visibility dimensions");
                constexpr auto visibilityName="reference-object-visibility-rg8.bin";
                writeReferencePlane(outputPath.parent_path()/visibilityName,depth->objectVisibility);
                output << ", \"objectVisibility\": " << std::quoted(visibilityName);
            }
            output << "},\n";
        }
        sceneRenderer_->appendCaptureManifestFields(output);
    } else {
        output
            << "  \"animationIndex\": 0,\n"
            << "  \"animation\": \"\",\n";
    }
    output
        << "  \"framePattern\": \"frame_%06d.png\"\n"
        << "}\n";
    if (!output) throw std::runtime_error("Failed to assemble capture manifest");
    captureReplay_.writeManifest(output.str());
}


void AzureRenderApp::drainGpuTimings() {
    // Called after all frame fences or the device have completed. A resize
    // can occur either before or after submission, before the slot advances.
    std::array<std::size_t, kMaxFramesInFlight> pending{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < kMaxFramesInFlight; ++i)
        if (timestampQuerySubmitted_[i] || timedSubmissions_[i].inspected) pending[count++] = i;
    std::sort(pending.begin(), pending.begin() + count, [&](auto a, auto b) {
        return timedSubmissions_[a].frame < timedSubmissions_[b].frame;
    });
    for (std::size_t i = 0; i < count; ++i) collectGpuTiming(pending[i]);
}

void AzureRenderApp::collectGpuTiming(const std::size_t frameIndex) {
    auto& submitted = timedSubmissions_[frameIndex];
    const bool inspect = submitted.inspected;
    if (!inspect && !timestampQuerySubmitted_[frameIndex]) return;
    submitted.inspected = false;
    if (submitted.localSerial) {
        auto* owner = submitted.localOwner == sceneRenderer_.get() ? sceneRenderer_.get() :
            submitted.localOwner == preparedRenderer_.get() ? preparedRenderer_.get() : nullptr;
        if (owner) owner->retireLocalRead(static_cast<unsigned>(frameIndex), localReadReport_);
        const auto& local = localReadReport_.complete;
        if (runOptions_.gpuTimingEnabled && local.serial == submitted.localSerial &&
            (localReadSamples_.empty() || localReadSamples_.back().serial < local.serial)) {
            if (localReadSamples_.size() == 8192) localReadSamples_.pop_front();
            localReadSamples_.push_back(local);
        }
    }
    submitted.localOwner = nullptr;
    if (!timestampQuerySubmitted_[frameIndex]) {
        if (inspect) applicationFrontend_->retireTimings(frameIndex, -1., {});
        return;
    }
    std::array<std::uint64_t, kTimestampQueryCount * 2> queryResults{};
    const VkResult queryResult = vkGetQueryPoolResults(
        gpu_.info().device,
        timestampQueryPools_[frameIndex],
        0,
        kTimestampQueryCount,
        sizeof(queryResults),
        queryResults.data(),
        sizeof(std::uint64_t) * 2,
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    timestampQuerySubmitted_[frameIndex] = false;
    if (queryResult != VK_NOT_READY) vkCheck(queryResult, "vkGetQueryPoolResults(timestamp)");

    std::array<std::uint64_t, kTimestampQueryCount> timestamps{};
    bool allAvailable = queryResult == VK_SUCCESS;
    for (std::size_t index = 0; index < kTimestampQueryCount; ++index) {
        const std::size_t resultIndex = index * 2;
        if (queryResults[resultIndex + 1] == 0) allAvailable = false;
        timestamps[index] = queryResults[resultIndex];
    }

    const std::uint64_t mask = gpu_.info().timestampValidBits >= 64
        ? std::numeric_limits<std::uint64_t>::max()
        : (std::uint64_t{1} << gpu_.info().timestampValidBits) - 1;
    const auto elapsedMilliseconds =
        [&](const std::uint64_t begin, const std::uint64_t end) {
        const std::uint64_t ticks = (end - begin) & mask;
        return static_cast<double>(ticks)
            * gpu_.info().timestampPeriodNanoseconds * 1.0e-6;
    };
    const double shadowMs =
        elapsedMilliseconds(timestamps[0], timestamps[1]);
    const double sceneMs =
        elapsedMilliseconds(timestamps[1], timestamps[2]);
    const double postProcessMs =
        elapsedMilliseconds(timestamps[2], timestamps[3]);
    const double frameMs =
        elapsedMilliseconds(timestamps[0], timestamps[3]);

    const auto readPasses = [&](bool includeCli) {
        if (!inspect) {
            if (includeCli) collectGpuPassTiming(frameIndex, true, nullptr);
            return;
        }
        std::vector<float> times;
        collectGpuPassTiming(frameIndex, includeCli, &times);
        const bool complete = queryResults[1] && queryResults[7];
        applicationFrontend_->retireTimings(frameIndex, complete ? frameMs : -1., times);
        if (submitted.localSerial && complete && !includeCli)
            localReadReport_.frame = {submitted.localSerial,
                static_cast<azurerender::rhi::LocalReadPath>(submitted.path), frameMs};
    };
    if (!runOptions_.gpuTimingEnabled || !allAvailable) {
        readPasses(false);
        return;
    }
    ++gpuTiming_.samples;
    gpuTiming_.shadowTotalMs += shadowMs;
    gpuTiming_.sceneTotalMs += sceneMs;
    gpuTiming_.postProcessTotalMs += postProcessMs;
    gpuTiming_.frameTotalMs += frameMs;
    if(gpuTiming_.frameSamplesMs.size()>=8192)gpuTiming_.frameSamplesMs.pop_front();
    gpuTiming_.frameSamplesMs.push_back(frameMs);
    if (gpuTiming_.samples == 1) {
        gpuTiming_.frameMinMs = frameMs;
        gpuTiming_.frameMaxMs = frameMs;
    } else {
        gpuTiming_.frameMinMs =
            std::min(gpuTiming_.frameMinMs, frameMs);
        gpuTiming_.frameMaxMs =
            std::max(gpuTiming_.frameMaxMs, frameMs);
    }
    readPasses(true);
    appendFrameTimingCsv(frameIndex,shadowMs, sceneMs, postProcessMs, frameMs);
}

void AzureRenderApp::collectGpuPassTiming(const std::size_t frameIndex, bool includeCli, std::vector<float>* inspection) {
    const bool aggregate = includeCli && runOptions_.gpuPassTimingEnabled;
    if (!aggregate && !inspection) return;
    const auto& names=timestampPassNames_[frameIndex];if(names.empty())return;
    if (inspection) inspection->assign(names.size(), -1.F);
    std::array<std::uint64_t,kMaximumTimedPasses*4> values{};
    const auto count=static_cast<std::uint32_t>(names.size()*2);
    const auto result=vkGetQueryPoolResults(gpu_.info().device,timestampQueryPools_[frameIndex],kTimestampQueryCount,count,
        count*2*sizeof(std::uint64_t),values.data(),2*sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if(result!=VK_SUCCESS&&result!=VK_NOT_READY)vkCheck(result,"vkGetQueryPoolResults(pass timestamps)");
    const auto mask=gpu_.info().timestampValidBits>=64?std::numeric_limits<std::uint64_t>::max():(std::uint64_t{1}<<gpu_.info().timestampValidBits)-1;
    const bool writeTrace = aggregate && !runOptions_.gpuTimingOutput.empty();
    nlohmann::json entries;
    if (writeTrace) entries = nlohmann::json::array();
    for(std::size_t i=0;i<names.size();++i){
        if(!values[4*i+1]||!values[4*i+3]){
            if (writeTrace) entries.push_back({{"name",names[i]},{"available",false}});
            continue;
        }
        const auto ticks=(values[4*i+2]-values[4*i])&mask;
        const double ms=static_cast<double>(ticks)*gpu_.info().timestampPeriodNanoseconds*1.e-6;
        if (inspection) (*inspection)[i] = static_cast<float>(ms);
        if (!aggregate) continue;
        if (writeTrace) entries.push_back({{"name",names[i]},{"available",true},{"milliseconds",ms}});
        auto found=std::find_if(gpuPassTiming_.begin(),gpuPassTiming_.end(),[&](const auto& item){return item.name==names[i];});
        if(found==gpuPassTiming_.end()){
            if(gpuPassTiming_.size()==128)continue;
            gpuPassTiming_.push_back({names[i],1,ms,ms,ms});
        }else{++found->samples;found->totalMs+=ms;found->minMs=std::min(found->minMs,ms);found->maxMs=std::max(found->maxMs,ms);}
    }
    if(!writeTrace)return;
    auto path=std::filesystem::u8path(runOptions_.gpuTimingOutput);path.replace_extension(".passes.jsonl");
    std::ofstream output(path,std::ios::binary|(gpuTiming_.samples==1?std::ios::trunc:std::ios::app));
    if(output)output<<nlohmann::json{{"frame",gpuTiming_.samples},{"passes",std::move(entries)}}.dump()<<'\n';
}

void AzureRenderApp::appendFrameTimingCsv(
    const std::size_t frameIndex,
    const double shadowMs,
    const double sceneMs,
    const double postProcessMs,
    const double frameMs) {
    const auto& submitted=timedSubmissions_.at(frameIndex);
    if(submitted.localSerial)
        localReadReport_.frame={submitted.localSerial,
            static_cast<azurerender::rhi::LocalReadPath>(submitted.path),frameMs};
    if(measuredPath_ && *measuredPath_!=submitted.path) mixedPaths_=true;
    measuredPath_=submitted.path;
    if (gpuTimingCsv_) {
        gpuTimingCsv_->append(submitted.frame, renderPathName(submitted.path), shadowMs, sceneMs, postProcessMs, frameMs);
    }
}

void AzureRenderApp::printGpuTimingSummary() const {
    if (!runOptions_.gpuTimingEnabled || gpuTiming_.samples == 0) {
        return;
    }
    const double count = static_cast<double>(gpuTiming_.samples);
    const double shadowAverage = gpuTiming_.shadowTotalMs / count;
    const double sceneAverage = gpuTiming_.sceneTotalMs / count;
    const double postAverage = gpuTiming_.postProcessTotalMs / count;
    const double frameAverage = gpuTiming_.frameTotalMs / count;
    // Percentiles describe the frames a user actually notices; a single stall
    // moves max without moving the mean, so both are reported.
    std::vector<double> sortedFrames(gpuTiming_.frameSamplesMs.begin(),gpuTiming_.frameSamplesMs.end());
    std::sort(sortedFrames.begin(), sortedFrames.end());
    const auto framePercentile = [&sortedFrames](const double percent) {
        if (sortedFrames.empty()) {
            return 0.0;
        }
        const double rank =
            percent / 100.0 * static_cast<double>(sortedFrames.size() - 1);
        const std::size_t low = static_cast<std::size_t>(rank);
        const std::size_t high =
            std::min(low + 1, sortedFrames.size() - 1);
        const double weight = rank - static_cast<double>(low);
        return sortedFrames[low] * (1.0 - weight) + sortedFrames[high] * weight;
    };
    const auto percentage = [frameAverage](const double value) {
        return frameAverage > 0.0
            ? value * 100.0 / frameAverage
            : 0.0;
    };
    std::stringstream summary;
    summary
        << std::fixed << std::setprecision(3)
        << "GPU timing samples: " << gpuTiming_.samples << '\n'
        << "  Shadow: " << shadowAverage << " ms ("
        << percentage(shadowAverage) << "%)\n"
        << "  Main scene: " << sceneAverage << " ms ("
        << percentage(sceneAverage) << "%)\n"
        << "  Internal outline: " << postAverage << " ms ("
        << percentage(postAverage) << "%)\n"
        << "  Total render: " << frameAverage << " ms avg, "
        << gpuTiming_.frameMinMs << " ms min, "
        << gpuTiming_.frameMaxMs << " ms max\n"
        << "  Percentiles: p50 " << framePercentile(50.0)
        << " ms, p95 " << framePercentile(95.0)
        << " ms, p99 " << framePercentile(99.0) << " ms\n"
        << "  Submission per frame: "
        << (submissionCounters_.frames > 0
                ? static_cast<double>(submissionCounters_.drawCalls)
                    / static_cast<double>(submissionCounters_.frames)
                : 0.0)
        << " draws, "
        << (submissionCounters_.frames > 0
                ? static_cast<double>(submissionCounters_.descriptorSetBinds)
                    / static_cast<double>(submissionCounters_.frames)
                : 0.0)
        << " descriptor binds\n  CPU recording: "
        << (submissionCounters_.frames > 0
            ? submissionCounters_.recordingMilliseconds / submissionCounters_.frames : 0.0)
        << " ms per frame, worker passes: " << submissionCounters_.workerRecordedPasses;
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", summary.str());

    if (runOptions_.gpuTimingOutput.empty()) {
        return;
    }
    const std::filesystem::path outputPath =
        std::filesystem::u8path(runOptions_.gpuTimingOutput);
    const std::filesystem::path parent = outputPath.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream output(outputPath, std::ios::binary);
    if (!output) {
        throw std::runtime_error(
            "Failed to create GPU timing report: "
            + outputPath.u8string());
    }
    nlohmann::json passTimings=nlohmann::json::array();
    for(const auto& pass:gpuPassTiming_)passTimings.push_back({{"name",pass.name},{"samples",pass.samples},{"averageMs",pass.totalMs/static_cast<double>(pass.samples)},{"minMs",pass.minMs},{"maxMs",pass.maxMs}});
    output
        << std::fixed << std::setprecision(6)
        << "{\n"
        << "  \"format\": \"Afterglow GPU timing v1\",\n"
        << "  \"gpu\": " << std::quoted(gpu_.info().selectedGpuName) << ",\n"
        << "  \"asset\": " << std::quoted(resolvedAssetPath_) << ",\n"
        << "  \"width\": " << gpu_.output().extent.width << ",\n"
        << "  \"height\": " << gpu_.output().extent.height << ",\n"
        << "  \"samples\": " << gpuTiming_.samples << ",\n"
        << "  \"presentTiming\": " << gpu_.timing().report().dump() << ",\n"
        << "  \"framePacing\": " << nlohmann::json{{"maximumRate", engineSettings_->get("runtime.maxFrameRate")},
            {"lastEffectiveRate", lastEffectiveFrameRate_}, {"rateChanges", frameRateChanges_},
            {"vsync", gpu_.usesWindowSurface() && engineSettings_->get("runtime.vsync").get<bool>()},
            {"presentMode", !gpu_.usesWindowSurface() ? "OFFSCREEN" :
                (gpu_.output().presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "FIFO")},
            {"waitFrames", framePacingWaitFrames_}, {"waitMilliseconds", framePacingWaitMilliseconds_},
            {"presentReturnFrames",presentReturnFrames_},{"presentReturnIntervalsMs",presentReturnIntervalsMs_}}.dump() << ",\n"
        << "  \"pipelineInspection\": " << (gpu_.inspection() ? gpu_.inspection()->jsonReport() : "null") << ",\n"
        << "  \"runtimeTraceFrames\": " << captureReplay_.routeFrames() << ",\n"
        << "  \"gpuPassTimings\": " << passTimings.dump() << ",\n"
        << "  \"deviceExecution\": " << nlohmann::json{
            {"graphicsFamily", gpu_.info().graphicsQueueFamily},
            {"computeFamily", gpu_.info().computeQueue ? nlohmann::json(gpu_.info().computeQueueFamily) : nlohmann::json(nullptr)},
            {"dynamicRendering", gpu_.info().dynamicRenderingEnabled}}.dump() << ",\n"
        << "  \"timestampPeriodNanoseconds\": "
        << gpu_.info().timestampPeriodNanoseconds << ",\n"
        << "  \"shadowAverageMs\": " << shadowAverage << ",\n"
        << "  \"mainSceneAverageMs\": " << sceneAverage << ",\n"
        << "  \"internalOutlineAverageMs\": " << postAverage << ",\n"
        << "  \"totalAverageMs\": " << frameAverage << ",\n"
        << "  \"totalMinMs\": " << gpuTiming_.frameMinMs << ",\n"
        << "  \"totalMaxMs\": " << gpuTiming_.frameMaxMs << ",\n"
        << "  \"totalP50Ms\": " << framePercentile(50.0) << ",\n"
        << "  \"totalP95Ms\": " << framePercentile(95.0) << ",\n"
        << "  \"totalP99Ms\": " << framePercentile(99.0) << ",\n"
        << "  \"cpuFrame\": {\n"
        << "    \"attempts\": " << submissionCounters_.frameAttempts << ",\n"
        << "    \"completedFrames\": " << submissionCounters_.completedCpuFrames << ",\n"
        << "    \"sampleOffsetFrame\": " << submissionCounters_.completedCpuFrames-submissionCounters_.workSamplesMs.size() << ",\n"
        << "    \"frameSlotWaitMilliseconds\": " << submissionCounters_.frameSlotWaitMilliseconds << ",\n"
        << "    \"acquireMilliseconds\": " << submissionCounters_.acquireMilliseconds << ",\n"
        << "    \"submitMilliseconds\": " << submissionCounters_.submitMilliseconds << ",\n"
        << "    \"presentMilliseconds\": " << submissionCounters_.presentMilliseconds << ",\n"
        << "    \"cpuFrameMilliseconds\": " << submissionCounters_.cpuFrameMilliseconds << ",\n"
        << "    \"workSamplesMs\": " << nlohmann::json(submissionCounters_.workSamplesMs).dump() << ",\n"
        << R"(    "workStageColumns": ["levelPoll","levelSnapshot","sceneFrame","rendererUpdate","recordCommands","other"],)" << "\n"
        << "    \"workStagesMs\": " << nlohmann::json(submissionCounters_.workStagesMs).dump() << ",\n"
        << R"(    "workDetails": {"levelPoll":{"columns":["preload","runtimeCommit","rendererCommit","fallbackLoad","other"],"samplesMs":)"
        << nlohmann::json(submissionCounters_.levelPollTimesMs).dump()
        << R"(},"sceneFrame":{"columns":["input","advance","presentation","renderScene","description","cameraPose","other"],"samplesMs":)"
        << nlohmann::json(submissionCounters_.sceneFrameTimesMs).dump() << "}},\n"
        << "    \"totalSamplesMs\": " << nlohmann::json(submissionCounters_.totalSamplesMs).dump() << ",\n"
        << "    \"waitSamplesMs\": " << nlohmann::json(submissionCounters_.waitSamplesMs).dump() << ",\n"
        << "    \"physicsSamplesMs\": " << nlohmann::json(submissionCounters_.physicsSamplesMs).dump() << ",\n"
        << "    \"physicsStepCounts\": " << nlohmann::json(submissionCounters_.physicsStepCounts).dump() << "\n"
        << "  },\n"
        << "  \"submission\": {\n"
        << "    \"frames\": " << submissionCounters_.frames << ",\n"
        << "    \"instances\": " << submissionCounters_.instances << ",\n"
        << "    \"indirectDrawCalls\": " << submissionCounters_.indirectDrawCalls << ",\n"
        << "    \"visibleInstances\": " << submissionCounters_.visibleInstances << ",\n"
        << "    \"visibleRatio\": " << (submissionCounters_.instances > 0
            ? static_cast<double>(submissionCounters_.visibleInstances) / submissionCounters_.instances : 0.0) << ",\n"
        << "    \"recordingMilliseconds\": " << submissionCounters_.recordingMilliseconds << ",\n"
        << "    \"graphPreparationMilliseconds\": " << submissionCounters_.graphPreparationMilliseconds << ",\n"
        << "    \"workerWaitMilliseconds\": " << submissionCounters_.workerWaitMilliseconds << ",\n"
        << "    \"graphExecutionMilliseconds\": " << submissionCounters_.graphExecutionMilliseconds << ",\n"
        << "    \"workerRecordedPasses\": " << submissionCounters_.workerRecordedPasses << ",\n"
        << "    \"workerRecordedChunks\": " << submissionCounters_.workerRecordedChunks << ",\n"
        << "    \"drawCalls\": " << submissionCounters_.drawCalls << ",\n"
        << "    \"descriptorSetBinds\": "
        << submissionCounters_.descriptorSetBinds << ",\n"
        << "    \"pipelineBinds\": "
        << submissionCounters_.pipelineBinds << ",\n"
        << "    \"pushConstantUpdates\": "
        << submissionCounters_.pushConstantUpdates << ",\n"
        << "    \"drawCallsPerFrame\": "
        << (submissionCounters_.frames > 0
                ? static_cast<double>(submissionCounters_.drawCalls)
                    / static_cast<double>(submissionCounters_.frames)
                : 0.0) << ",\n"
        << "    \"descriptorSetBindsPerFrame\": "
        << (submissionCounters_.frames > 0
                ? static_cast<double>(submissionCounters_.descriptorSetBinds)
                    / static_cast<double>(submissionCounters_.frames)
                : 0.0) << "\n"
        << "  },\n"
        << "  \"allocator\": {\n"
        << "    \"bufferAllocations\": "
        << gpu_.allocator().statistics().bufferAllocations << ",\n"
        << "    \"imageAllocations\": "
        << gpu_.allocator().statistics().imageAllocations << ",\n"
        << "    \"liveBuffers\": "
        << gpu_.allocator().statistics().liveBuffers << ",\n"
        << "    \"liveImages\": "
        << gpu_.allocator().statistics().liveImages << ",\n"
        << "    \"bufferBytes\": "
        << gpu_.allocator().statistics().bufferBytes << ",\n"
        << "    \"imageBytes\": "
        << gpu_.allocator().statistics().imageBytes << ",\n"
        << "    \"liveBufferBytes\": " << gpu_.allocator().statistics().liveBufferBytes << ",\n"
        << "    \"liveImageBytes\": " << gpu_.allocator().statistics().liveImageBytes << ",\n"
        << "    \"deviceLocalPeakBytes\": " << gpu_.allocator().statistics().deviceLocalPeakBytes << ",\n"
        << "    \"bufferMemoryProperties\": {\n"
        << "      \"samples\": " << gpu_.allocator().statistics().bufferMemoryPropertySamples << ",\n"
        << "      \"liveDeviceLocalBytes\": " << gpu_.allocator().statistics().liveDeviceLocalBufferBytes << ",\n"
        << "      \"liveNonDeviceLocalBytes\": " << gpu_.allocator().statistics().liveNonDeviceLocalBufferBytes << ",\n"
        << "      \"liveMappedDeviceBytes\": " << gpu_.allocator().statistics().liveMappedDeviceBufferBytes << ",\n"
        << "      \"liveMappedNonLocalDeviceBytes\": " << gpu_.allocator().statistics().liveMappedNonLocalDeviceBufferBytes << "\n"
        << "    }\n"
        << "  },\n"
        << "  \"resourceFrames\": ";
    resourceFrameSamples_.write(output);
    output<<",\n";
    output << "  \"sceneWidth\": " << renderExtent_.width << ",\n"
           << "  \"sceneHeight\": " << renderExtent_.height << ",\n";
    if(sceneRenderer_)sceneRenderer_->appendCaptureManifestFields(output);
    output
        << "  \"renderPath\": " << std::quoted(
               mixedPaths_ ? std::string("mixed") : renderPathName(measuredPath_.value_or(renderSettings_.renderPath))) << "\n"
        << "}\n";
    if (!output) {
        throw std::runtime_error(
            "Failed to write GPU timing report: "
            + outputPath.u8string());
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", "GPU timing report: " + outputPath.u8string());
}

std::string AzureRenderApp::renderPathName(azurerender::RenderSettings::RenderPath path) {
    switch (path) {
    case azurerender::RenderSettings::RenderPath::Subpasses:
        return "subpasses";
    case azurerender::RenderSettings::RenderPath::DynamicRendering:
        return "dynamic";
    default:
        return "traditional";
    }
}

#include "AzureRenderApp.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "runtime/LevelRenderSettings.hpp"

#include "assets/image/ImageEncoder.hpp"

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

void AzureRenderApp::prepareCaptureDirectory() {
    const std::filesystem::path directory = std::filesystem::u8path(runOptions_.captureDirectory);
    if (std::filesystem::exists(directory)) {
        if (!std::filesystem::is_directory(directory)) {
            throw std::runtime_error(
                "Capture path is not a directory: "
                + directory.u8string());
        }
        if (!std::filesystem::is_empty(directory)) {
            throw std::runtime_error(
                "Capture directory must be empty: "
                + directory.u8string());
        }
    } else if (!std::filesystem::create_directories(directory)) {
        throw std::runtime_error(
            "Failed to create capture directory: "
            + directory.u8string());
    }
}

void AzureRenderApp::writeCaptureManifest(
    const std::uint64_t renderedFrames) const {
    const std::filesystem::path outputPath =
        std::filesystem::u8path(runOptions_.captureDirectory)
        / "capture_manifest.json";
    std::ofstream output(outputPath, std::ios::binary);
    if (!output) {
        throw std::runtime_error(
            "Failed to create capture manifest: "
            + outputPath.u8string());
    }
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
        << qaCameraName_ << '|'
        << qaLightName_ << '|'
        << runOptions_.qaLightScan << '|'
        << runOptions_.qaAnimation << '|'
        << qaEffectName_ << '|'
        << qaEffectStateName_ << '|'
        << qaIsolationName_ << '|'
        << renderSettings_.diagnosticView << '|'
        << runOptions_.qaDisableFaceCulling << '|'
        << runOptions_.qaDisableDepthTest << '|'
        << captureNear << '|'
        << captureFar << '|'
        << effectiveRenderSettings_.shadowDistance << '|'
        << qaIsolationMode_ << '|'
        << qaEffectMode_ << '|'
        << qaEffectEnabled_ << '|'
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
                << ':' << static_cast<unsigned>(material.displayTransform);
            for (const float parameter : material.styleParameters) {
            qaState << ':' << parameter;
        }
        for (const float parameter : material.featureParameters) {
            qaState << ':' << parameter;
        }
        }
    }
    if (runOptions_.qaShowcasePresentation) qaState << "|showcase";
    const std::string qaStateHash = fnv1a64Hex(qaState.str());
    output
        << "{\n"
        << "  \"format\": \"Afterglow PNG sequence v1\",\n"
        << "  \"asset\": " << std::quoted(resolvedAssetPath_) << ",\n"
        << "  \"gpu\": " << std::quoted(selectedGpuName_) << ",\n"
        << "  \"width\": " << runOptions_.width << ",\n"
        << "  \"height\": " << runOptions_.height << ",\n"
        << "  \"fps\": " << runOptions_.captureFps << ",\n"
        << "  \"capturedFrames\": " << capturedFrames_ << ",\n"
        << "  \"renderedFrames\": " << renderedFrames << ",\n"
        << "  \"durationSeconds\": "
        << static_cast<double>(capturedFrames_)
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
        << "    \"strength\": " << effectiveRenderSettings_.bloom.strength << "\n"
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
        << "  \"gradeSettings\": {\n"
        << "    \"schemaVersion\": "
        << azurerender::GradeSettings::kSchemaVersion << ",\n"
        << "    \"exposureEv\": " << effectiveRenderSettings_.grade.exposureEv << ",\n"
        << "    \"saturation\": " << effectiveRenderSettings_.grade.saturation << ",\n"
        << "    \"contrast\": " << effectiveRenderSettings_.grade.contrast << ",\n"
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
        << "      \"dimension\": " << (gradeLut.asset.empty()?0:colorGradingLut_->dimension()) << ",\n"
        << "      \"inputDomain\": " << std::quoted(gradeLut.asset.empty()?"linear":
            (colorGradingLut_->inputDomain()==azurerender::ColorGradingInputDomain::Linear?"linear":"logc3-full-log")) << ",\n"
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
        << (qaHarnessEnabled_ ? "true" : "false") << ",\n"
        << "  \"qaCamera\": " << std::quoted(qaCameraName_) << ",\n"
        << "  \"qaLight\": " << std::quoted(qaLightName_) << ",\n"
        << "  \"qaLightScan\": " << (runOptions_.qaLightScan ? "true" : "false") << ",\n"
        << "  \"qaAnimation\": " << (runOptions_.qaAnimation ? "true" : "false") << ",\n"
        << "  \"sceneWorldCoordinates\": " << (runOptions_.sceneDocument.has_value() || runOptions_.editorSession != nullptr ? "true" : "false") << ",\n"
        << "  \"qaEffect\": " << std::quoted(qaEffectName_) << ",\n"
        << "  \"qaEffectState\": "
        << std::quoted(qaEffectStateName_) << ",\n"
        << "  \"qaIsolation\": "
        << std::quoted(qaIsolationName_) << ",\n"
        << "  \"qaExposureEv\": " << runOptions_.qaExposureEv.value_or(0.F) << ",\n"
        << "  \"qaPresentation\": \"" << (runOptions_.qaShowcasePresentation ? "showcase" : "component") << "\",\n"
        << "  \"qaDisableFaceCulling\": " << (runOptions_.qaDisableFaceCulling ? "true" : "false") << ",\n"
        << "  \"qaDisableDepthTest\": " << (runOptions_.qaDisableDepthTest ? "true" : "false") << ",\n"
        << "  \"cameraNear\": " << captureNear << ",\n"
        << "  \"cameraFar\": " << captureFar << ",\n"
        << "  \"antiAliasing\": " << effectiveRenderSettings_.antiAliasing << ",\n"
        << "  \"nprLighting\": " << azurerender::encodeNprLighting(renderSettings_.nprLighting).dump() << ",\n"
        << "  \"antiAliasingPipeline\": " << std::quoted(runOptions_.qaShowcasePresentation?"showcase-spatial-v1":sceneMultisampling_?"native-hdr-multisample-v1":temporalReconstruction_&&sceneRenderer_&&sceneRenderer_->capabilities().supportsMotionVectors?"native-hdr-temporal-v4":"linear-display-spatial-v1") << ",\n"
        << "  \"rasterizationSamples\": " << (sceneMultisampling_?4:1) << ",\n"
        << "  \"multisampleRequested\": " << (multisampleRequested_?"true":"false") << ",\n"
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
        << "  \"sceneDisplayMaskImages\": " << displayMaskImages_.size() << ",\n"
        << "  \"sceneDisplayMaskBytes\": " << std::uint64_t(sceneRenderExtent_.width)*sceneRenderExtent_.height*displayMaskImages_.size() << ",\n"
        << "  \"shadowDistance\": " << effectiveRenderSettings_.shadowDistance << ",\n"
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
        constexpr std::array<const char*, 5> kChapterNames = {
            "beauty",
            "world-normal",
            "internal-outline",
            "shadow-map",
            "beauty-hud",
        };
        const std::uint64_t chapterFrames =
            runOptions_.captureFrameLimit / 5;
        const std::uint64_t fadeFrames =
            std::min<std::uint64_t>(
                chapterFrames / 3,
                std::max<std::uint64_t>(
                    1,
                    static_cast<std::uint64_t>(
                        runOptions_.captureFps * 35 / 100)));
        const std::uint64_t titleFrames =
            std::min<std::uint64_t>(
                chapterFrames,
                static_cast<std::uint64_t>(
                    runOptions_.captureFps * 2));
        output
            << ",\n  \"technicalFadeFrames\": "
            << fadeFrames
            << ",\n  \"technicalTitleFrames\": "
            << titleFrames
            << ",\n  \"technicalChapters\": [\n";
        for (std::size_t chapter = 0;
             chapter < kChapterNames.size();
             ++chapter) {
            output
                << "    {\"name\": "
                << std::quoted(kChapterNames[chapter])
                << ", \"startFrame\": "
                << chapter * chapterFrames
                << ", \"endFrameExclusive\": "
                << (chapter + 1) * chapterFrames
                << "}"
                << (chapter + 1 < kChapterNames.size() ? "," : "")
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
    if (!output) {
        throw std::runtime_error(
            "Failed to write capture manifest: "
            + outputPath.u8string());
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "capture", "Capture manifest: " + outputPath.u8string());
}


void AzureRenderApp::collectGpuTiming(const std::size_t frameIndex) {
    if (!runOptions_.gpuTimingEnabled
        || !timestampQuerySubmitted_[frameIndex]) {
        return;
    }
    std::array<std::uint64_t, kTimestampQueryCount * 2> queryResults{};
    const VkResult queryResult = vkGetQueryPoolResults(
        device_,
        timestampQueryPools_[frameIndex],
        0,
        kTimestampQueryCount,
        sizeof(queryResults),
        queryResults.data(),
        sizeof(std::uint64_t) * 2,
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    timestampQuerySubmitted_[frameIndex] = false;
    if (queryResult == VK_NOT_READY) {
        return;
    }
    vkCheck(queryResult, "vkGetQueryPoolResults(timestamp)");

    std::array<std::uint64_t, kTimestampQueryCount> timestamps{};
    for (std::size_t index = 0; index < kTimestampQueryCount; ++index) {
        const std::size_t resultIndex = index * 2;
        if (queryResults[resultIndex + 1] == 0) {
            return;
        }
        timestamps[index] = queryResults[resultIndex];
    }

    const std::uint64_t mask = timestampValidBits_ >= 64
        ? std::numeric_limits<std::uint64_t>::max()
        : (std::uint64_t{1} << timestampValidBits_) - 1;
    const auto elapsedMilliseconds =
        [&](const std::uint64_t begin, const std::uint64_t end) {
        const std::uint64_t ticks = (end - begin) & mask;
        return static_cast<double>(ticks)
            * timestampPeriodNanoseconds_ * 1.0e-6;
    };
    const double shadowMs =
        elapsedMilliseconds(timestamps[0], timestamps[1]);
    const double sceneMs =
        elapsedMilliseconds(timestamps[1], timestamps[2]);
    const double postProcessMs =
        elapsedMilliseconds(timestamps[2], timestamps[3]);
    const double frameMs =
        elapsedMilliseconds(timestamps[0], timestamps[3]);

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
    collectGpuPassTiming(frameIndex);
    appendFrameTimingCsv(shadowMs, sceneMs, postProcessMs, frameMs);
}

void AzureRenderApp::collectGpuPassTiming(const std::size_t frameIndex) {
    if(!runOptions_.gpuPassTimingEnabled)return;
    const auto& names=timestampPassNames_[frameIndex];if(names.empty())return;
    std::array<std::uint64_t,kMaximumTimedPasses*4> values{};
    const auto count=static_cast<std::uint32_t>(names.size()*2);
    const auto result=vkGetQueryPoolResults(device_,timestampQueryPools_[frameIndex],kTimestampQueryCount,count,
        count*2*sizeof(std::uint64_t),values.data(),2*sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if(result!=VK_SUCCESS&&result!=VK_NOT_READY)vkCheck(result,"vkGetQueryPoolResults(pass timestamps)");
    const auto mask=timestampValidBits_>=64?std::numeric_limits<std::uint64_t>::max():(std::uint64_t{1}<<timestampValidBits_)-1;
    nlohmann::json entries=nlohmann::json::array();
    for(std::size_t i=0;i<names.size();++i){
        if(!values[4*i+1]||!values[4*i+3]){entries.push_back({{"name",names[i]},{"available",false}});continue;}
        const auto ticks=(values[4*i+2]-values[4*i])&mask;
        const double ms=static_cast<double>(ticks)*timestampPeriodNanoseconds_*1.e-6;
        entries.push_back({{"name",names[i]},{"available",true},{"milliseconds",ms}});
        auto found=std::find_if(gpuPassTiming_.begin(),gpuPassTiming_.end(),[&](const auto& item){return item.name==names[i];});
        if(found==gpuPassTiming_.end()){
            if(gpuPassTiming_.size()==128)continue;
            gpuPassTiming_.push_back({names[i],1,ms,ms,ms});
        }else{++found->samples;found->totalMs+=ms;found->minMs=std::min(found->minMs,ms);found->maxMs=std::max(found->maxMs,ms);}
    }
    if(runOptions_.gpuTimingOutput.empty())return;
    auto path=std::filesystem::u8path(runOptions_.gpuTimingOutput);path.replace_extension(".passes.jsonl");
    std::ofstream output(path,std::ios::binary|(gpuTiming_.samples==1?std::ios::trunc:std::ios::app));
    if(output)output<<nlohmann::json{{"frame",gpuTiming_.samples},{"passes",std::move(entries)}}.dump()<<'\n';
}

void AzureRenderApp::appendFrameTimingCsv(
    const double shadowMs,
    const double sceneMs,
    const double postProcessMs,
    const double frameMs) {
    if (gpuTimingCsv_) {
        gpuTimingCsv_->append(gpuTiming_.samples, renderPathName(), shadowMs, sceneMs, postProcessMs, frameMs);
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
        << "  \"gpu\": " << std::quoted(selectedGpuName_) << ",\n"
        << "  \"asset\": " << std::quoted(resolvedAssetPath_) << ",\n"
        << "  \"width\": " << swapchainExtent_.width << ",\n"
        << "  \"height\": " << swapchainExtent_.height << ",\n"
        << "  \"samples\": " << gpuTiming_.samples << ",\n"
        << "  \"framePacing\": " << nlohmann::json{{"maximumRate", engineSettings_->get("runtime.maxFrameRate")},
            {"vsync", usesWindowSurface() && engineSettings_->get("runtime.vsync").get<bool>()},
            {"presentMode", !usesWindowSurface() ? "OFFSCREEN" :
                (selectedPresentMode_ == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "FIFO")},
            {"waitFrames", framePacingWaitFrames_}, {"waitMilliseconds", framePacingWaitMilliseconds_}}.dump() << ",\n"
        << "  \"pipelineInspection\": " << (pipelineInspection_ ? pipelineInspection_->jsonReport() : "null") << ",\n"
        << "  \"runtimeTraceFrames\": " << gameRouteFrames_.size() << ",\n"
        << "  \"gpuPassTimings\": " << passTimings.dump() << ",\n"
        << "  \"deviceExecution\": " << nlohmann::json{
            {"graphicsFamily", graphicsQueueFamily_},
            {"computeFamily", computeQueue_ ? nlohmann::json(computeQueueFamily_) : nlohmann::json(nullptr)},
            {"dynamicRendering", dynamicRenderingEnabled_}}.dump() << ",\n"
        << "  \"timestampPeriodNanoseconds\": "
        << timestampPeriodNanoseconds_ << ",\n"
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
        << gpuAllocator_.statistics().bufferAllocations << ",\n"
        << "    \"imageAllocations\": "
        << gpuAllocator_.statistics().imageAllocations << ",\n"
        << "    \"liveBuffers\": "
        << gpuAllocator_.statistics().liveBuffers << ",\n"
        << "    \"liveImages\": "
        << gpuAllocator_.statistics().liveImages << ",\n"
        << "    \"bufferBytes\": "
        << gpuAllocator_.statistics().bufferBytes << ",\n"
        << "    \"imageBytes\": "
        << gpuAllocator_.statistics().imageBytes << ",\n"
        << "    \"liveBufferBytes\": " << gpuAllocator_.statistics().liveBufferBytes << ",\n"
        << "    \"liveImageBytes\": " << gpuAllocator_.statistics().liveImageBytes << ",\n"
        << "    \"deviceLocalPeakBytes\": " << gpuAllocator_.statistics().deviceLocalPeakBytes << ",\n"
        << "    \"bufferMemoryProperties\": {\n"
        << "      \"samples\": " << gpuAllocator_.statistics().bufferMemoryPropertySamples << ",\n"
        << "      \"liveDeviceLocalBytes\": " << gpuAllocator_.statistics().liveDeviceLocalBufferBytes << ",\n"
        << "      \"liveNonDeviceLocalBytes\": " << gpuAllocator_.statistics().liveNonDeviceLocalBufferBytes << ",\n"
        << "      \"liveMappedDeviceBytes\": " << gpuAllocator_.statistics().liveMappedDeviceBufferBytes << ",\n"
        << "      \"liveMappedNonLocalDeviceBytes\": " << gpuAllocator_.statistics().liveMappedNonLocalDeviceBufferBytes << "\n"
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
               renderPathName()) << "\n"
        << "}\n";
    if (!output) {
        throw std::runtime_error(
            "Failed to write GPU timing report: "
            + outputPath.u8string());
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", "GPU timing report: " + outputPath.u8string());
}

std::string AzureRenderApp::renderPathName() const {
    switch (renderSettings_.renderPath) {
    case azurerender::RenderSettings::RenderPath::Subpasses:
        return "subpasses";
    case azurerender::RenderSettings::RenderPath::DynamicRendering:
        return "dynamic";
    default:
        return "traditional";
    }
}

void AzureRenderApp::saveScreenshot(
    const void* pixelData,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::string& requestedOutputPath, bool sequenceFrame) {
    if (pendingSequenceWrite_.valid()) pendingSequenceWrite_.get();
    const std::size_t byteCount =
        static_cast<std::size_t>(width) * height * 4;
    std::vector<std::uint8_t> rgba(byteCount);
    std::memcpy(rgba.data(), pixelData, byteCount);

    const bool bgra =
        swapchainFormat_ == VK_FORMAT_B8G8R8A8_SRGB
        || swapchainFormat_ == VK_FORMAT_B8G8R8A8_UNORM;
    const bool rgbaFormat =
        swapchainFormat_ == VK_FORMAT_R8G8B8A8_SRGB
        || swapchainFormat_ == VK_FORMAT_R8G8B8A8_UNORM;
    if (!bgra && !rgbaFormat) {
        throw std::runtime_error(
            "Screenshot only supports 8-bit RGBA/BGRA swapchain formats");
    }
    if (bgra) {
        for (std::size_t pixel = 0; pixel < byteCount; pixel += 4) {
            std::swap(rgba[pixel], rgba[pixel + 2]);
        }
    }

    std::filesystem::path outputPath;
    if (requestedOutputPath.empty()) {
        const std::filesystem::path captureDirectory =
            resourceLocator_.captureDirectory();
        std::filesystem::create_directories(captureDirectory);
        const auto timestamp = std::chrono::duration_cast<
            std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        outputPath =
            captureDirectory
            / ("capture_" + std::to_string(timestamp) + ".png");
    } else {
        outputPath = std::filesystem::u8path(requestedOutputPath);
    }
    if (sequenceFrame) {
        pendingSequenceWrite_ = std::async(std::launch::async,
            [outputPath, width, height, pixels = std::move(rgba)] {
                azurerender::writeRgba8Png(outputPath, width, height, pixels.data());
            });
        return;
    }
    azurerender::writeRgba8Png(outputPath,width,height,rgba.data());
    if (requestedOutputPath.empty()) {
        azurerender::RuntimeDiagnostics::instance().print(
            "capture", "Screenshot saved: " + outputPath.u8string());
    }
}

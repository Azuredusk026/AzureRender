#include "app/capture/CaptureState.hpp"

#include "app/AzureRenderOptions.hpp"
#include "app/QaProfile.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "render/ViewSampling.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "app/TechnicalSequence.hpp"
#include "render/ColorGradingLut.hpp"

#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace azurerender::capture {
namespace {
void appendMetadata(std::ostream& output, const CaptureSession& session, const CaptureView& view) {
    constexpr std::array<const char*, 5> kDiagnosticNames = {
        "beauty",
        "world-normal",
        "internal-outline",
        "shadow-map",
        "depth",
    };
    output
        << "{\n"
        << "  \"format\": \"Afterglow PNG sequence v1\",\n"
        << "  \"asset\": " << std::quoted(session.asset) << ",\n"
        << "  \"gpu\": " << std::quoted(session.gpu) << ",\n"
        << "  \"width\": " << session.options.width << ",\n"
        << "  \"height\": " << session.options.height << ",\n"
        << "  \"fps\": " << session.options.captureFps << ",\n"
        << "  \"capturedFrames\": " << session.captured << ",\n"
        << "  \"renderedFrames\": " << session.rendered << ",\n"
        << "  \"durationSeconds\": "
        << static_cast<double>(session.captured)
               / static_cast<double>(session.options.captureFps)
        << ",\n"
        << "  \"portfolioMode\": "
        << (session.options.portfolioMode ? "true" : "false") << ",\n"
        << "  \"diagnosticView\": "
        << std::quoted(kDiagnosticNames.at(view.authored.diagnosticView)) << ",\n"
        << "  \"stylizedLighting\": "
        << (view.authored.stylizedLightingEnabled ? "true" : "false") << ",\n"
        << "  \"internalOutline\": "
        << (view.authored.innerOutlineEnabled ? "true" : "false") << ",\n"
        << "  \"renderSettingsVersion\": "
        << RenderSettings::kSchemaVersion << ",\n";
}

void appendShading(std::ostream& output, const CaptureView& view) {
    const auto& bloom = view.effective.bloom;
    output
        << "  \"shadowSettings\": {\n"
        << "    \"schemaVersion\": "
        << ShadowSettings::kSchemaVersion << ",\n"
        << "    \"maximumFilterRadiusTexels\": "
        << view.authored.shadow.maximumFilterRadiusTexels << "\n"
        << "  },\n"
        << "  \"faceSdfSettings\": {\n"
        << "    \"schemaVersion\": "
        << FaceSdfSettings::kSchemaVersion << ",\n"
        << "    \"enabled\": "
        << (view.authored.faceSdf.enabled ? "true" : "false") << ",\n"
        << "    \"mirrorHorizontal\": "
        << (view.authored.faceSdf.mirrorHorizontal ? "true" : "false")
        << ",\n"
        << "    \"threshold\": " << view.authored.faceSdf.threshold
        << ",\n"
        << "    \"softness\": " << view.authored.faceSdf.softness
        << ",\n"
        << "    \"noseShadowStrength\": "
        << view.authored.faceSdf.noseShadowStrength << ",\n"
        << "    \"jawShadowStrength\": "
        << view.authored.faceSdf.jawShadowStrength << ",\n"
        << "    \"shadowColor\": ["
        << view.authored.faceSdf.shadowColor[0] << ", "
        << view.authored.faceSdf.shadowColor[1] << ", "
        << view.authored.faceSdf.shadowColor[2] << ", "
        << view.authored.faceSdf.shadowColor[3] << "]\n"
        << "  },\n";
    view.screen.bloom.writeCapture(output, bloom);
    output
        << "  \"outlineSettings\": {\n"
        << "    \"schemaVersion\": "
        << OutlineSettings::kSchemaVersion << ",\n"
        << "    \"strength\": " << view.authored.outline.strength << ",\n"
        << "    \"depthThreshold\": "
        << view.authored.outline.depthThreshold << ",\n"
        << "    \"normalThreshold\": "
        << view.authored.outline.normalThreshold << ",\n"
        << "    \"color\": ["
        << view.authored.outline.color[0] << ", "
        << view.authored.outline.color[1] << ", "
        << view.authored.outline.color[2] << "]\n"
        << "  },\n";
}

void appendDisplay(std::ostream& output, const CaptureView& view, const CaptureState& state) {
    const auto& grade = view.effective.grade;
    const auto& gradeLut = grade.lut;
    const auto& dispersion = grade.lensDispersion;
    const auto& jitter = grade.sourceJitterPixels;
    const auto& lens = view.effective.lens;
    output
        << "  \"screenLens\": {\n"
        << "    \"rain\": " << lens.rain << ", \"ripple\": " << lens.ripple << ",\n"
        << "    \"radius\": " << lens.radius << ", \"focus\": " << lens.focus << ", \"range\": " << lens.range << ",\n"
        << "    \"weatherFirst\": " << (lens.weatherFirst ? "true" : "false") << "\n"
        << "  },\n"
        << "  \"gradeSettings\": {\n"
        << "    \"schemaVersion\": "
        << GradeSettings::kSchemaVersion << ",\n"
        << "    \"exposureEv\": " << view.effective.grade.exposureEv << ",\n"
        << "    \"saturation\": " << view.effective.grade.saturation << ",\n"
        << "    \"vibrance\": " << view.effective.grade.vibrance << ",\n"
        << "    \"contrast\": " << view.effective.grade.contrast << ",\n"
        << "    \"toneCurve\": \"" << (grade.toneCurve == ToneCurve::Neutral ? "neutral" : "aces") << "\",\n"
        << "    \"whiteBalance\": [" << grade.whiteBalance[0] << ", " << grade.whiteBalance[1] << "],\n"
        << "    \"lutContribution\": " << grade.lutContribution << ",\n"
        << "    \"lift\": [" << grade.lift[0] << ", " << grade.lift[1] << ", " << grade.lift[2] << "],\n"
        << "    \"gamma\": [" << grade.gamma[0] << ", " << grade.gamma[1] << ", " << grade.gamma[2] << "],\n"
        << "    \"tint\": ["
        << view.effective.grade.tint[0] << ", "
        << view.effective.grade.tint[1] << ", "
        << view.effective.grade.tint[2] << "],\n"
        << "    \"lensDispersion\": [" << dispersion[0] << ", " << dispersion[1] << "],\n"
        << "    \"sourceJitterPixels\": [" << jitter[0] << ", " << jitter[1] << "],\n"
        << "    \"toneMappingEnabled\": "
        << (view.effective.grade.toneMappingEnabled ? "true" : "false") << ",\n"
        << "    \"lut\": {\n"
        << "      \"schemaVersion\": " << ColorGradingLutSettings::kSchemaVersion << ",\n"
        << "      \"asset\": " << std::quoted(gradeLut.asset) << ",\n"
        << "      \"exposureMultiplier\": " << gradeLut.exposureMultiplier << ",\n"
        << "      \"dimension\": " << (gradeLut.asset.empty()?0:view.screen.lutDimension) << ",\n"
        << "      \"inputDomain\": " << std::quoted(gradeLut.asset.empty()?"linear":
            (view.screen.lutDomain==ColorGradingInputDomain::Linear?"linear":"logc3-full-log")) << ",\n"
        << "      \"outputDomain\": \"linear\",\n"
        << "      \"fingerprintAlgorithm\": \"FNV-1a-64\",\n"
        << "      \"fingerprint\": " << std::quoted(state.lutHash) << "\n"
        << "    }\n"
        << "  },\n"
        << "  \"hudEnabled\": "
        << (view.hud ? "true" : "false") << ",\n";
}

void appendCamera(std::ostream& output, const CaptureSession& session, const CaptureView& view,
                  const CaptureState& state) {
    output
        << "  \"cameraProjection\": {\"schemaVersion\": " << CameraViewDescriptor::kLayoutVersion
        << ", \"offsetNdc\": [" << (view.effective.cameraView?view.effective.cameraView->projectionOffsetX:0)
        << ", " << (view.effective.cameraView?view.effective.cameraView->projectionOffsetY:0) << "]},\n"
        << "  \"cameraLens\": " << state.lens.dump() << ",\n"
        << "  \"cameraUp\": " << state.cameraUp.dump() << ",\n"
        << "  \"qaHarnessVersion\": \"CQ-0-v1\",\n"
        << "  \"qaHarnessEnabled\": "
        << (view.qa.enabled ? "true" : "false") << ",\n"
        << "  \"qaCamera\": " << std::quoted(view.qa.camera.name) << ",\n"
        << "  \"qaLight\": " << std::quoted(view.qa.light.name) << ",\n"
        << "  \"qaLightScan\": " << (session.options.qaLightScan ? "true" : "false") << ",\n"
        << "  \"qaAnimation\": " << (session.options.qaAnimation ? "true" : "false") << ",\n"
        << "  \"sceneWorldCoordinates\": " << (session.options.sceneDocument.has_value() || session.options.editorSession != nullptr ? "true" : "false") << ",\n"
        << "  \"qaEffect\": " << std::quoted(view.qa.effect.name) << ",\n"
        << "  \"qaEffectState\": "
        << std::quoted(view.qa.state) << ",\n"
        << "  \"qaIsolation\": "
        << std::quoted(view.qa.isolationName()) << ",\n"
        << "  \"qaExposureEv\": " << view.qa.exposureEv << ",\n"
        << "  \"qaPresentation\": \"" << (view.qa.showcase ? "showcase" : "component") << "\",\n"
        << "  \"qaDisableFaceCulling\": " << (session.options.qaDisableFaceCulling ? "true" : "false") << ",\n"
        << "  \"qaDisableDepthTest\": " << (session.options.qaDisableDepthTest ? "true" : "false") << ",\n"
        << "  \"cameraNear\": " << state.nearPlane << ",\n"
        << "  \"cameraFar\": " << state.farPlane << ",\n";
}

void appendSampling(std::ostream& output, const CaptureView& view, const CaptureRaster& raster,
                    const CaptureState& state) {
    const auto* msaa = view.sampling.multisample();
    const auto* temporal = view.sampling.temporal();
    const auto* motion = view.sampling.motion();
    const auto pipeline = view.qa.showcase ? "showcase-spatial-v1" :
        msaa ? "native-hdr-multisample-v1" :
        temporal && view.scene && view.scene->capabilities().supportsMotionVectors ?
            "native-hdr-temporal-v4" : "linear-display-spatial-v1";
    output
        << "  \"antiAliasing\": " << view.effective.antiAliasing << ",\n"
        << (state.filterAfterResolve ? "  \"msaaEdgeFilter\": true,\n" : "")
        << "  \"nprLighting\": " << encodeNprLighting(view.authored.nprLighting).dump() << ",\n"
        << "  \"antiAliasingPipeline\": " << std::quoted(pipeline) << ",\n"
        << "  \"rasterizationSamples\": " << (msaa?static_cast<unsigned>(msaa->samples()):1U) << ",\n"
        << "  \"multisampleRequested\": " << (view.sampling.multisampleRequested()?"true":"false") << ",\n"
        << "  \"requestedRasterizationSamples\": " << raster.requestedSamples << ",\n"
        << "  \"multisampleSourceSlots\": " << (msaa?raster.slots:0) << ",\n"
        << "  \"sceneAttachmentFormats\": [" << raster.color << "," << raster.depth << "," << raster.normal << "],\n"
        << "  \"multisampleBytes\": " << (msaa?msaa->byteSize():0) << ",\n"
        << "  \"multisampleAllocatedBytes\": " << (msaa?msaa->allocatedByteSize():0) << ",\n"
        << "  \"multisampleFallback\": " << std::quoted(view.sampling.multisampleFallback()) << ",\n"
        << "  \"temporalRequested\": " << (view.sampling.temporalRequested()?"true":"false") << ",\n"
        << "  \"temporalHistorySubmission\": " << (temporal?temporal->historySubmission():0) << ",\n"
        << "  \"temporalBytes\": " << (temporal?temporal->byteSize():0) << ",\n"
        << "  \"temporalHistoryBytes\": " << view.sampling.historyBytes() << ",\n"
        << "  \"temporalDisplayMaskFormat\": \"R16G16_SFLOAT\",\n"
        << "  \"temporalDisplayMaskBytes\": " << (temporal?temporal->displayMaskByteSize():0) << ",\n"
        << "  \"motionBytes\": " << (motion?motion->byteSize():0) << ",\n"
        << "  \"temporalMotionShared\": " << (motion?"true":"false") << ",\n"
        << "  \"temporalFallback\": " << std::quoted(view.sampling.temporalFallback()) << ",\n"
        << "  \"sceneRenderWidth\": " << raster.extent.width << ",\n"
        << "  \"sceneRenderHeight\": " << raster.extent.height << ",\n"
        << "  \"sceneDisplayMaskFormat\": \"R8_UNORM\",\n"
        << "  \"sceneDisplayMaskImages\": " << raster.masks << ",\n"
        << "  \"sceneDisplayMaskBytes\": " << std::uint64_t(raster.extent.width)*raster.extent.height*raster.masks << ",\n"
        << "  \"shadowDistance\": " << view.effective.shadowDistance << ",\n"
        << (state.cascadeFractions.empty() ? std::string{} : "  \"shadowCascadeFractions\": " + state.cascadeFractions + ",\n")
        << "  \"mainLightShadowFilter\": " << mainLightShadowFilterReport(
            view.shadows, view.effective.shadow.filter).dump()
        << ",\n";
}

void appendIdentity(std::ostream& output, const CaptureSession& session, const CaptureView& view,
                    const CaptureState& state) {
    output
        << "  \"qaStateHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"qaStateFingerprintVersion\": " << (state.materials.hasToon ? 5 : 4) << ",\n"
        << "  \"qaStateHash\": " << std::quoted(state.fingerprint) << ",\n"
        << "  \"toonRampFormat\": \"AzureRender Toon Ramp Profiles v1\",\n"
        << "  \"toonRampVersion\": 1,\n"
        << "  \"toonRampClassCount\": 10,\n"
        << "  \"toonRampProfile\": "
        << std::quoted(session.rampProfile.u8string()) << ",\n"
        << "  \"toonRampProfileHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"toonRampProfileHash\": "
        << std::quoted(state.rampProfileHash) << ",\n"
        << "  \"toonRampAtlas\": "
        << std::quoted(session.rampAtlas.u8string()) << ",\n"
        << "  \"toonRampAtlasHashAlgorithm\": \"FNV-1a-64\",\n"
        << "  \"toonRampAtlasHash\": "
        << std::quoted(state.rampAtlasHash) << ",\n"
        << "  \"qaCameraPosition\": ["
        << view.position[0] << ", " << view.position[1] << ", "
        << view.position[2] << "],\n"
        << "  \"qaCameraTarget\": ["
        << view.target[0] << ", " << view.target[1] << ", "
        << view.target[2] << "],\n"
        << "  \"qaModelRotationRadians\": " << view.rotation << ",\n"
        << "  \"qaShowcasePreset\": " << view.authored.showcasePreset << ",\n"
        << "  \"showcasePresetVersion\": "
        << kShowcasePresetVersion << ",\n"
        << "  \"showcasePresetName\": "
        << std::quoted(std::string(showcasePresetName(
               view.authored.showcasePreset))) << ",\n"
        << "  \"materialProfileSchemaVersion\": " << (state.materials.hasToon ? 2 : 1) << ",\n"
        << "  \"materialInventory\": [\n";
    output << state.materials.inventory << "  ],\n";
}

void appendChapters(std::ostream& output, const CaptureSession& session) {
    output
        << "  \"technicalSequence\": "
        << (session.options.technicalSequence ? "true" : "false");
    if (session.options.technicalSequence) {
        const TechnicalSequence sequence(session.options.captureFrameLimit, session.options.captureFps);
        const auto& chapters = kTechnicalChapters;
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
}
} // namespace

std::string captureManifest(const CaptureSession& session, const CaptureView& view, const CaptureRaster& raster) {
    if (!session.options.captureFps) throw std::invalid_argument("Missing capture frame rate");
    const auto state = CaptureState::resolve(session, view);
    std::ostringstream output;
    appendMetadata(output, session, view);
    appendShading(output, view);
    appendDisplay(output, view, state);
    appendCamera(output, session, view, state);
    appendSampling(output, view, raster, state);
    appendIdentity(output, session, view, state);
    appendChapters(output, session);
    appendCaptureAttachments(output, session.output.parent_path(), view.scene);
    output
        << "  \"framePattern\": \"frame_%06d.png\"\n"
        << "}\n";
    if (!output) throw std::runtime_error("Failed to assemble capture manifest");
    return output.str();
}
} // namespace azurerender::capture

#include "app/capture/CaptureState.hpp"

#include "app/AzureRenderOptions.hpp"
#include "app/QaProfile.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "render/ViewSampling.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "assets/AssetFingerprint.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace azurerender::capture {
namespace {
std::string fileKey(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Failed to hash file: " + path.u8string());
    AssetFingerprint key;
    std::array<char, 4096> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        key.append({buffer.data(), static_cast<std::size_t>(input.gcount())});
    }
    if (input.bad()) throw std::runtime_error("Failed to read capture input: " + path.u8string());
    return key.hex();
}

nlohmann::json resolveCamera(CaptureState& state, const RenderSettings& settings) {
    const auto& camera = settings.cameraView;
    state.nearPlane = camera ? camera->nearPlane : settings.cameraNear;
    state.farPlane = camera ? camera->farPlane : settings.cameraFar;
    if (!camera) return nullptr;
    state.cameraUp = camera->up;
    const bool ortho = camera->projection == CameraProjectionKind::Orthographic;
    state.lens = {{"schemaVersion", 1}, {"projection", ortho ? "orthographic" : "perspective"},
                  {"nearPlane", state.nearPlane}, {"farPlane", state.farPlane},
                  {"offsetNdc", {camera->projectionOffsetX, camera->projectionOffsetY}}};
    if (ortho) state.lens["orthographicHeight"] = camera->orthoHeight;
    else state.lens["verticalFovRadians"] = camera->fov;
    return {{"position", camera->position}, {"target", camera->target}, {"up", camera->up}};
}

void appendLook(std::ostream& qaState, const CaptureView& view, const CaptureState& state) {
    const auto& gradeLut = view.effective.grade.lut;
    qaState
        << view.authored.stylizedLightingEnabled << '|'
        << view.authored.innerOutlineEnabled << '|'
        << RenderSettings::kSchemaVersion << '|'
        << ShadowSettings::kSchemaVersion << '|'
        << view.authored.shadow.maximumFilterRadiusTexels << '|'
        << FaceSdfSettings::kSchemaVersion << '|'
        << view.authored.faceSdf.enabled << '|'
        << view.authored.faceSdf.mirrorHorizontal << '|'
        << view.authored.faceSdf.threshold << '|'
        << view.authored.faceSdf.softness << '|'
        << view.authored.faceSdf.noseShadowStrength << '|'
        << view.authored.faceSdf.jawShadowStrength << '|';
    for (const float channel : view.authored.faceSdf.shadowColor) {
        qaState << channel << ',';
    }
    qaState
        << '|' << BloomSettings::kSchemaVersion
        << '|' << view.effective.bloom.enabled
        << '|' << view.effective.bloom.threshold
        << '|' << view.effective.bloom.strength;
    const auto& bloom = view.effective.bloom;
    const auto& grade = view.effective.grade;
    const auto& lens = view.effective.lens;
    if (lens.active())
        qaState << "|screenLens|" << lens.rain << '|' << lens.ripple << '|' << lens.radius << '|'
                << lens.focus << '|' << lens.range << '|' << lens.weatherFirst;
    if (grade.lift != std::array<float, 3>{} || grade.gamma != std::array<float, 3>{1.F, 1.F, 1.F}) {
        qaState << "|liftGamma";
        for (const float channel : grade.lift) qaState << '|' << channel;
        for (const float channel : grade.gamma) qaState << '|' << channel;
    }
    view.screen.bloom.appendCaptureKey(qaState, bloom);
    if (grade.toneCurve != ToneCurve::Aces || grade.lutContribution != 1.F ||
        grade.whiteBalance != std::array<float, 2>{})
        qaState << "|displayTransform|" << static_cast<unsigned>(grade.toneCurve) << '|'
                << grade.whiteBalance[0] << '|' << grade.whiteBalance[1] << '|' << grade.lutContribution;
    qaState
        << '|' << OutlineSettings::kSchemaVersion
        << '|' << view.authored.outline.strength
        << '|' << view.authored.outline.depthThreshold
        << '|' << view.authored.outline.normalThreshold;
    for (const float channel : view.authored.outline.color) {
        qaState << '|' << channel;
    }
    qaState
        << '|' << GradeSettings::kSchemaVersion
        << '|' << view.effective.grade.exposureEv
        << '|' << view.effective.grade.saturation
        << '|' << view.effective.grade.contrast
        << '|' << view.effective.grade.toneMappingEnabled
        << '|' << gradeLut.asset << '|' << gradeLut.exposureMultiplier << '|' << state.lutHash;
    if (view.effective.grade.vibrance != 0.F)
        qaState << "|vibrance|" << view.effective.grade.vibrance;
    const auto& dispersion = view.effective.grade.lensDispersion;
    if (dispersion != std::array<float, 2>{})
        qaState << "|lensDispersion|" << dispersion[0] << '|' << dispersion[1];
    const auto& jitter = view.effective.grade.sourceJitterPixels;
    if (jitter != std::array<float, 2>{})
        qaState << "|sourceJitterPixels|" << jitter[0] << '|' << jitter[1];
    for (const float channel : view.effective.grade.tint) {
        qaState << '|' << channel;
    }
    qaState << '|' << encodeNprLighting(view.authored.nprLighting).dump();
}
} // namespace

CaptureState CaptureState::resolve(const CaptureSession& session, const CaptureView& view) {
    CaptureState state;
    state.rampProfileHash = fileKey(session.rampProfile);
    state.rampAtlasHash = fileKey(session.rampAtlas);
    const auto& lut = view.effective.grade.lut;
    if (!lut.asset.empty()) state.lutHash = fileKey(
        lut.resolvedAsset.empty() ? std::filesystem::u8path(lut.asset) : lut.resolvedAsset);
    const auto cameraPose = resolveCamera(state, view.effective);
    std::ostringstream qaState;
    qaState
        << session.asset << '|'
        << view.qa.camera.name << '|'
        << view.qa.light.name << '|'
        << session.options.qaLightScan << '|'
        << session.options.qaAnimation << '|'
        << view.qa.effect.name << '|'
        << view.qa.state << '|'
        << view.qa.isolationName() << '|'
        << view.authored.diagnosticView << '|'
        << session.options.qaDisableFaceCulling << '|'
        << session.options.qaDisableDepthTest << '|'
        << state.nearPlane << '|'
        << state.farPlane << '|'
        << view.effective.shadowDistance << '|'
        << view.qa.view.shaderMode << '|'
        << view.qa.effect.mode << '|'
        << view.qa.effectEnabled() << '|'
        << view.authored.showcasePreset << '|'
        << view.rotation << '|'
        << view.position[0] << ',' << view.position[1] << ','
        << view.position[2] << '|'
        << view.target[0] << ',' << view.target[1] << ','
        << view.target[2] << '|';
    appendLook(qaState, view, state);
    if (view.effective.cameraView) {
        const auto& camera = *view.effective.cameraView;
        if (camera.projectionOffsetX != 0 || camera.projectionOffsetY != 0)
            qaState << "|camera-projection-v2|" << camera.projectionOffsetX << '|' << camera.projectionOffsetY;
    }
    qaState << "|camera-lens-v1|" << state.lens.dump() << "|camera-pose-v1|" << cameraPose.dump()
            << '|' << state.rampProfileHash << '|' << state.rampAtlasHash;
    const auto* scene = view.scene ? view.scene->sceneState() : nullptr;
    state.materials = CaptureMaterials::collect(scene ? scene->asset : nullptr);
    qaState << state.materials.stateKey;
    if (view.qa.showcase) qaState << "|showcase";
    const auto& fractions = view.effective.shadow.cascadeFractions;
    if (!fractions.empty()) {
        state.cascadeFractions = encodeShadowCascadeFractions(fractions).dump();
        qaState << "|shadowCascadeFractions=" << state.cascadeFractions;
    }
    state.filterAfterResolve = view.effective.msaaEdgeFilter && view.sampling.multisample() &&
        view.effective.antiAliasing == 4 && !view.qa.showcase && !view.effective.diagnosticView;
    if (state.filterAfterResolve) qaState << "|msaaEdgeFilter=1";
    const auto kernel = static_cast<std::uint32_t>(view.effective.shadow.resolve(view.shadows.filter));
    if (kernel) qaState << "|mainLightShadowFilter=" << kernel;
    state.fingerprint = AssetFingerprint::of(qaState.str());
    return state;
}
} // namespace azurerender::capture

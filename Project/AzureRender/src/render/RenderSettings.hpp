#pragma once

#include "extensions/SceneType.hpp"
#include "render/features/shadows/ShadowSettings.hpp"
#include "extensions/SceneSettings.hpp"
#include "render/EnvironmentSpecular.hpp"
#include "render/ScreenSpaceReflection.hpp"
#include "render/features/FeatureDefaults.hpp"
#include "render/NprLighting.hpp"
#include "assets/UnlitTextureLayers.hpp"
#include "render/CameraViewDescriptor.hpp"
#include "render/RenderPipelineSelection.hpp"
#include <optional>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace azurerender {
class FeatureSettingsBag;
class SettingRegistry;
void registerRenderSettings(SettingRegistry& registry);

inline constexpr std::uint32_t kShowcasePresetVersion = 1;

struct OutlineSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    float silhouetteWidthPixels = .8F;
    float strength = 0.40F;
    float depthThreshold = 0.18F;
    float normalThreshold = 0.20F;
    std::array<float, 3> color{0.008F, 0.013F, 0.022F};
};

struct CharacterPresentationSettings {
    bool backgroundEnabled = true;
    bool platformEnabled = true;
    bool showcaseBackdrop = false;
};

enum class SkyMode : std::uint32_t { Procedural = 0, Environment = 1, Solid = 2 };
struct SkySettings {
    SkyMode mode = SkyMode::Procedural;
    std::array<float,3> color{.035F,.045F,.065F};
    float intensity = 1.F;
    float rotationDegrees = 0.F;
};

struct RenderSettings : FeatureDefaults {
    static constexpr std::uint32_t kSchemaVersion = 20;
    bool showcasePlatformFeature = true;
    // 0: off, 1: edge adaptive, 2: four-sample supersampling, 3: native temporal, 4: per-sample MSAA.
    std::uint32_t antiAliasing = 1;
    float cameraNear = .1F;
    float cameraFar = 100.0F;
    std::optional<CameraViewDescriptor> cameraView;
    float shadowDistance = 100.0F;

    // The string selection overrides the legacy renderer selector when authored.
    SceneType sceneType = SceneType::Character;
    std::optional<RenderPipelineSelection> pipeline;

    // FYP benchmark: render path under evaluation. Traditional = separate
    // render passes; Subpasses / DynamicRendering select the alternative
    // execution model (subpass-local reads / VK_KHR_dynamic_rendering).
    enum class RenderPath : std::uint32_t {
        Traditional = 0,
        Subpasses = 1,
        DynamicRendering = 2,
    };

    RenderPath renderPath = RenderPath::Traditional;
    // View-only controls for the optional same-pixel lighting pass.
    float localLightStrength = 1.0F;
    unsigned localLightView = 0;
    bool stylizedLightingEnabled = true;
    // Explicit local lights and authored environment, without showcase fill/rim.
    bool sceneLightingEnabled = false;
    EnvironmentSpecularModel environmentSpecularModel=EnvironmentSpecularModel::LegacySchlick;
    ScreenSpaceReflectionSettings screenSpaceReflection;
    NprLightingSettings nprLighting;
    UnlitEffectFrame unlitEffects;
    float styleMaskStrength = 1.0F;
    float diffuseBandThreshold = 0.40F;
    std::uint32_t showcasePreset = 0;
    bool innerOutlineEnabled = true;
    bool silhouetteOutlineEnabled = true;
    std::uint32_t diagnosticView = 0;
    std::array<float, 2> morphWeights{{0.0F, 0.0F}};
    OutlineSettings outline;
    ShadowSettings shadow;
    SceneSettings sceneSettings;
    CharacterPresentationSettings characterPresentation;
    SkySettings sky;
    std::uint32_t pathTraceSamples=256;
    std::uint32_t pathTraceBounces=6;
    bool pathTraceDenoise=false;
    std::uint32_t pathTraceSeed=0;

    // Per-view runtime setting. Scene documents retain their authored sampling mode.
    static constexpr std::uint32_t kMinScalePercent = 35;
    static constexpr std::uint32_t kMaxScalePercent = 100;
    std::uint32_t scalePercent = kMaxScalePercent;
    bool msaaEdgeFilter = false;
    // Immutable per-view overrides from versioned volume components.
    std::shared_ptr<const FeatureSettingsBag> featureSettings;
};

void validateRenderSettings(const RenderSettings& settings);
[[nodiscard]] RenderSettings migrateRenderSettings(
    RenderSettings settings,
    std::uint32_t sourceSchemaVersion);

[[nodiscard]] std::string_view showcasePresetName(std::uint32_t preset);
void applyShowcasePresetLook(
    RenderSettings& settings,
    std::uint32_t preset);
void loadShowcasePresetCatalog(const std::filesystem::path& path);

}  // namespace azurerender

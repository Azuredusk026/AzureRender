#pragma once

#include "extensions/SceneType.hpp"
#include "render/CascadedShadow.hpp"
#include "extensions/SceneSettings.hpp"
#include "render/EnvironmentSpecular.hpp"
#include "render/ScreenSpaceReflection.hpp"
#include "render/ScreenLensSettings.hpp"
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

struct FaceSdfSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    bool enabled = true;
    bool mirrorHorizontal = false;
    float threshold = 0.50F;
    float softness = 0.08F;
    float noseShadowStrength = 0.0F;
    float jawShadowStrength = 0.0F;
    std::array<float, 4> shadowColor{0.55F, 0.36F, 0.34F, 0.55F};
};

struct BloomSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    bool enabled = true;
    float threshold = 1.05F;
    float strength = 0.16F;
    float softKnee = 0.0F;
    // An absent override inherits the render host's pyramid spread.
    std::optional<float> scatter;
};

struct OutlineSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    float silhouetteWidthPixels = .8F;
    float strength = 0.40F;
    float depthThreshold = 0.18F;
    float normalThreshold = 0.20F;
    std::array<float, 3> color{0.008F, 0.013F, 0.022F};
};

struct ColorGradingLutSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;
    std::string asset;
    float exposureMultiplier = 1.0F;
    // Resolved by the content layer. Authoring serialization retains asset.
    std::filesystem::path resolvedAsset;
    std::string resourceFingerprint;
};

enum class ToneCurve : std::uint8_t { Aces, Neutral };

struct GradeSettings {
    static constexpr std::uint32_t kSchemaVersion = 2;

    float exposureEv = 0.0F;
    float saturation = 1.0F;
    float contrast = 1.0F;
    std::array<float, 3> tint{1.0F, 1.0F, 1.0F};
    std::array<float, 3> lift{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gamma{1.0F, 1.0F, 1.0F};
    float vignetteStrength = 0.0F;
    float vignetteInner = 0.45F;
    float vignetteOuter = 1.15F;
    bool toneMappingEnabled = true;
    ColorGradingLutSettings lut;
    // Green and blue radial sampling offsets relative to red in normalized UV.
    std::array<float, 2> lensDispersion{};
    // Known displacement of a captured sample in HDR input pixels (+right, +down).
    std::array<float, 2> sourceJitterPixels{};
    ToneCurve toneCurve = ToneCurve::Aces;
    std::array<float, 2> whiteBalance{}; // Temperature and tint in [-100, 100].
    float lutContribution = 1.0F;
    // Adaptive chroma in scene-linear space. Independent of display saturation.
    float vibrance = 0.F;
};

struct ShadowSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    // Maximum PCSS penumbra radius measured in shadow-map texels.
    float maximumFilterRadiusTexels = 8.0F;
    ShadowCascadeFractions cascadeFractions;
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

struct RenderSettings {
    static constexpr std::uint32_t kSchemaVersion = 20;
    bool faceSdfFeature=true,showcasePlatformFeature=true;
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
    struct Layered {
        unsigned view = 0;
        float light = 1.F, weather = 1.F, blur = 1.F;
    } layered;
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
    FaceSdfSettings faceSdf;
    BloomSettings bloom;
    ScreenLensSettings lens;
    OutlineSettings outline;
    ShadowSettings shadow;
    GradeSettings grade;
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
    // Resolved per view. Authored values live in versioned ECS components.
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

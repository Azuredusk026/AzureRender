#pragma once

#include "app/QaIsolation.hpp"
#include "render/RenderSettings.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct AzureRenderOptions;

namespace azurerender {

enum class QaFraming { Scene, Subject, Fixed, Sweep };

struct QaCameraPreset {
    std::string_view name = "none";
    QaFraming framing = QaFraming::Scene;
    float angle = 0;
    std::array<float, 3> position{};
    std::array<float, 3> target{};
};

inline constexpr QaCameraPreset kSubjectView{
    "full-body-front", QaFraming::Subject, 0, {0.F, 1.18F, 3.55F}, {0.F, .12F, 0.F}};
inline constexpr QaCameraPreset kFaceView{
    "face-front", QaFraming::Fixed, 0.7853981633974483F, {.915F, 1.507F, 1.046F}, {0.F, .82F, 0.F}};

struct QaLightPreset {
    std::string_view name = "current";
    std::uint32_t look = 0;  // Keep the scene's lighting.
};

struct QaEffectPreset {
    std::string_view name = "none";
    std::uint32_t mode = 0;
    std::string_view isolation{};  // Empty when the effect and its view have the same name.
};

// Names point to static catalog entries, never to command-line storage.
struct QaProfile {
    std::optional<RenderSettings::RenderPath> renderPath;
    bool enabled = false;
    bool showcase = false;
    float exposureEv = 0;
    QaCameraPreset camera;
    QaLightPreset light;
    QaEffectPreset effect;
    std::string_view state = "enabled";
    QaIsolationView view = *findQaIsolation("beauty");

    [[nodiscard]] bool effectEnabled() const noexcept { return state != "disabled"; }
    [[nodiscard]] std::string_view isolationName() const noexcept {
        return state == "isolation" ? effect.name : view.name;
    }
    void applyLook(RenderSettings& settings, const RenderSettings& requested) const;
    void applyFrame(RenderSettings& settings) const;
    [[nodiscard]] std::string describe() const;
    [[nodiscard]] static bool supportsShowcase(const RenderSettings& settings) noexcept;
    void validateOutput(const RenderSettings& settings, bool standalone) const;
};

[[nodiscard]] bool hasQaOverrides(const AzureRenderOptions& options) noexcept;
[[nodiscard]] QaProfile resolveQaProfile(const AzureRenderOptions& options);

}  // namespace azurerender

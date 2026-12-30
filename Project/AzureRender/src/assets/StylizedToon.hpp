#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace azurerender {
class ToonEmissionTrack;

// Source colors are sRGB; opacity, texture masks and light limits are linear.
struct StylizedToon {
    using Color = std::array<float, 4>;
    using Triple = std::array<float, 3>;
    static constexpr Color disabled{1, 1, 1, 0};
    struct Band {
        Color color = disabled;
        float border = .5F;
        float blur = 0;
        float receive = 1;
    };
    Band shadow{{.65F, .65F, .65F, 1}};
    Band shadow2nd{}, shadow3rd{};
    float shadowStrength = 1, shadowEnvStrength = 0, shadowBorderRange = 0;
    float shadowMainStrength = 0, backfaceForceShadow = 0;
    bool shadowPostAO = false;
    std::optional<float> aaStrength;
    bool receiveLocalShadows = true;
    bool rimBackfaceMask = false;
    bool backlightBackfaceMask = false;
    std::optional<std::uint32_t> probeAnchor;
    Color shadowBorderColor = disabled;
    Triple shadowMaskScale{1, 1, 1}, shadowMaskBias{};
    float lightMinLimit = 0, lightMaxLimit = 1, asUnlit = 0;

    Color rimColor = disabled, rimIndirColor = disabled;
    float rimBorder = .5F, rimBlur = 0, rimFresnelPower = 3;
    float rimDirRange = 0, rimDirStrength = 0;
    float rimIndirRange = 0, rimIndirBorder = .5F, rimIndirBlur = 0;
    float rimEnableLighting = 1, rimShadowMask = 0, rimMainStrength = 0;
    Color rimShadeColor = disabled;
    float rimShadeBorder = .5F, rimShadeBlur = 0, rimShadeFresnelPower = 1;

    Color backlightColor = disabled;
    float backlightBorder = .5F, backlightBlur = 0, backlightDirectivity = 3;
    float backlightReceiveShadow = 1, backlightMainStrength = 1;
    float backlightViewStrength = 1, backlightNormalStrength = 1;
    // Absent uses the presence of matcapTex. An explicitly enabled
    // MatCap without an assigned image samples white.
    std::optional<bool> matcapEnabled;
    float matcapEnableLighting = 0, matcapMainStrength = 0;
    Color matcapColor{1, 1, 1, 1};
    enum class Blend { Normal, Add, Screen, Multiply };
    Blend matcapBlendMode = Blend::Add;
    Color reflectionColor = disabled;
    float smoothness = .5F, specularBorder = .5F, specularBlur = 0;
    bool specularToon = false, applySpecular = true, applyReflection = true;
    float outlineWidth = 0;
    Color outlineColor{0, 0, 0, 1};
    std::shared_ptr<const ToonEmissionTrack> emissionColorTrack;

    // Texture indices follow the glTF texture table, not the image table.
    static constexpr std::array<const char*, 7> textureNames{
        "shadowBorderMask", "outlineTex", "rimShadeMask", "matcapTex",
        "backlightColorTex", "rimColorTex", "reflectionColorTex"};
    std::array<int, textureNames.size()> textures{-1, -1, -1, -1, -1, -1, -1};
    static constexpr std::size_t firstSlot = 2;
    static constexpr bool colorSlot(std::size_t slot) { return slot != 2 && slot != 4; }
    // Exactly representable in the fourth style component. Zero in the
    // upper field means centered coverage, 1..65536 encode UNORM16 + 1.
    [[nodiscard]] unsigned lightingWord() const noexcept {
        unsigned word = (receiveLocalShadows ? 1U : 0U) | (rimBackfaceMask ? 2U : 0U) |
                        (backlightBackfaceMask ? 4U : 0U);
        if (aaStrength && *aaStrength >= 0 && *aaStrength <= 1) {
            const auto quantized = static_cast<unsigned>(*aaStrength * 65535.F + .5F);
            word |= (quantized + 1U) << 3U;
        }
        return word;
    }

    [[nodiscard]] unsigned flags() const {
        // 0: toon lobe, 1: omit environment, 2..8: texture bits, 9: anchor,
        // 10..22: fixed-point shadow strength, 23: omit specular.
        // All combinations are exactly representable by a 32-bit float.
        unsigned value = specularToon ? 1U : 0U;
        if (!applyReflection) value |= 1U << 1;
        if (!applySpecular) value |= 1U << 23;
        if (probeAnchor) value |= 1U << 9;
        value |= static_cast<unsigned>(shadowMainStrength * 4096.F + .5F) << 10;
        for (std::size_t i = 0; i < textures.size(); ++i)
            if (textures[i] >= 0) value |= 1U << (firstSlot + i);
        return value;
    }
};
} // namespace azurerender

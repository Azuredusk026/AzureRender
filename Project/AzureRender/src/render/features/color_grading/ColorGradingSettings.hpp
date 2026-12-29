#pragma once
#include "render/features/FeatureValue.hpp"
#include <filesystem>

namespace azurerender {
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
    static constexpr const char* kVolumeId = "azure.volume.color-grading";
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
    // The scene-linear order applies contrast about middle grey and
    // vignetting before lift/gamma/gain, preserving values above white.
    bool sceneLinear = false;
    std::array<float, 3> sceneTint{1.F, 1.F, 1.F};

    template <class Visit> static void controls(Visit visit) {
        visit(feature::Control{"toneMapping", "toneMappingEnabled", "色调映射"}, &GradeSettings::toneMappingEnabled,
              0., 1.);
        visit(feature::Control{"toneCurve", "toneCurve", "映射曲线"}, &GradeSettings::toneCurve, 0., 1.);
        visit(feature::Control{"whiteBalance", "temperature", "色温", "balanceTint", "色调"},
              &GradeSettings::whiteBalance, -100., 100.);
        visit(feature::Control{"lutContribution", "lutContribution", "查找表权重"}, &GradeSettings::lutContribution,
              0., 1.);
        visit(feature::Control{"saturation", "saturation", "饱和度"}, &GradeSettings::saturation, 0., 2.);
        visit(feature::Control{"vibrance", "vibrance", "鲜艳度"}, &GradeSettings::vibrance, -2., 3.);
        visit(feature::Control{"sceneLinearGrade", "sceneLinear", "场景线性调色"},
              &GradeSettings::sceneLinear, 0., 1.);
        visit(feature::Control{"sceneTint", "sceneTint", "场景染色"}, &GradeSettings::sceneTint, 0., 4.);
        visit(feature::Control{"contrast", "contrast", "对比度"}, &GradeSettings::contrast, 0., 2.);
        visit(feature::Control{"tint", "tint", "增益"}, &GradeSettings::tint, 0., 2.);
        visit(feature::Control{"gradeLift", "lift", "暗部"}, &GradeSettings::lift, -1., 1.);
        visit(feature::Control{"gradeGamma", "gamma", "伽马"}, &GradeSettings::gamma, .2, 4.);
        visit(feature::Control{"vignetteStrength", "vignetteStrength", "暗角强度"},
              &GradeSettings::vignetteStrength, 0., 1.);
        visit(feature::Control{"vignetteInner", "vignetteInner", "暗角内径"}, &GradeSettings::vignetteInner, 0.,
              2.);
        visit(feature::Control{"vignetteOuter", "vignetteOuter", "暗角外径"}, &GradeSettings::vignetteOuter, .05,
              3.);
        visit(feature::Control{"lensDispersion", "fringeGreen", "绿色色差", "fringeBlue", "蓝色色差"},
              &GradeSettings::lensDispersion, -.05, .05);
        visit(feature::Control{nullptr, "exposureEv", "曝光"}, &GradeSettings::exposureEv, -8., 8.);
    }
    void validate() const {
        feature::validateControls(*this);
        if (!std::isfinite(lut.exposureMultiplier) || lut.exposureMultiplier <= 0 ||
            lut.exposureMultiplier > 65536.F)
            throw std::invalid_argument("grade.lut.exposureMultiplier must be finite and in (0,65536]");
        if (lut.asset.size() > 4096 || lut.asset.find('\0') != std::string::npos)
            throw std::invalid_argument("grade.lut.asset reference is invalid");
        for (float offset : sourceJitterPixels)
            feature::requireRange(offset, -.5F, .5F, "grade.sourceJitterPixels");
    }
    void blendFrom(const GradeSettings& source, float weight) {
        source.validate();
        // Sample jitter and resolved LUT resources stay with their view.
        feature::blendControls(*this, source, weight);
    }
    void migrate(std::uint32_t version) {
        if (version < 14) lut = {};
    }
};
} // namespace azurerender

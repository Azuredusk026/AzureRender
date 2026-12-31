#pragma once

#include "animation/AnimationCurve.hpp"

#include <array>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender {

// Immutable material input. The scene owns the clock, including pause and seek.
class ToonEmissionTrack final {
public:
    using Color = std::array<float, 3>;
    enum class Binding { Material, Renderer };

    static ToonEmissionTrack read(const nlohmann::json& input, const std::string& context);
    [[nodiscard]] Color sample(double seconds) const;
    [[nodiscard]] const Color& restColor() const noexcept { return rest_; }
    [[nodiscard]] Binding binding() const noexcept { return binding_; }
    [[nodiscard]] const std::string& sourceFingerprint() const noexcept { return sourceFingerprint_; }

private:
    ToonEmissionTrack(AnimationCurve curve, bool srgb, bool loop, double offset, Binding binding);

    double duration_, offset_;
    bool srgb_, loop_;
    Binding binding_;
    Color rest_{1.F, 1.F, 1.F};
    PreparedAnimationCurve curve_;
    std::string sourceFingerprint_;
};

} // namespace azurerender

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

    static ToonEmissionTrack read(const nlohmann::json& input, const std::string& context);
    [[nodiscard]] Color sample(double seconds) const;

private:
    ToonEmissionTrack(AnimationCurve curve, bool srgb, bool loop, double offset);

    double duration_, offset_;
    bool srgb_, loop_;
    PreparedAnimationCurve curve_;
};

} // namespace azurerender

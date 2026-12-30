#include "assets/ToonEmissionTrack.hpp"
#include "assets/StylizedToonMaterial.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;

double number(const Json& input, double low, double high) {
    if (!input.is_number()) throw std::invalid_argument("expected number");
    const double value = input.get<double>();
    if (!std::isfinite(value) || value < low || value > high)
        throw std::invalid_argument("number outside supported range");
    return value;
}

void append(AnimationCurve& curve, const Json& key, const char* name, bool tangent = false) {
    const auto it = key.find(name);
    if (it == key.end() || !it->is_array() || it->size() != 3)
        throw std::invalid_argument(std::string("expected RGB triple for ") + name);
    for (const auto& v : *it)
        curve.values.push_back(static_cast<float>(number(v, tangent ? -4096 : 0, tangent ? 4096 : 1)));
}

AnimationCurve parseCurve(const Json& input) {
    AnimationCurve curve;
    curve.width = 3;
    const auto& mode = input.at("interpolation");
    if (mode == "linear") curve.interpolation = CurveInterpolation::Linear;
    else if (mode == "step") curve.interpolation = CurveInterpolation::Step;
    else if (mode == "cubicSpline") curve.interpolation = CurveInterpolation::CubicSpline;
    else throw std::invalid_argument("unknown interpolation");

    const bool cubic = curve.interpolation == CurveInterpolation::CubicSpline;
    const auto& keys = input.at("keys");
    if (!keys.is_array() || keys.size() < 2 || keys.size() > 256)
        throw std::invalid_argument("expected 2 to 256 keys");
    curve.times.reserve(keys.size());
    curve.values.reserve(keys.size() * (cubic ? 9 : 3));
    for (const auto& key : keys) {
        if (!key.is_object() || key.size() != (cubic ? 4U : 2U))
            throw std::invalid_argument("unexpected key fields");
        const double t = number(key.at("time"), 0, 86400);
        if (curve.times.empty() && t != 0) throw std::invalid_argument("first key must start at zero");
        curve.times.push_back(static_cast<float>(t));
        if (cubic) append(curve, key, "inSlope", true);
        append(curve, key, "value");
        if (cubic) append(curve, key, "outSlope", true);
    }
    return curve;
}
} // namespace

ToonEmissionTrack::ToonEmissionTrack(AnimationCurve curve, bool srgb, bool loop, double offset)
    : duration_(curve.times.back()), offset_(offset), srgb_(srgb), loop_(loop), curve_(std::move(curve)) {}

ToonEmissionTrack ToonEmissionTrack::read(const Json& input, const std::string& context) {
    const auto prefix = context + " stylizedToon.emissionColorTrack: ";
    try {
        if (!input.is_object() || input.size() != 4 + input.count("offsetSeconds"))
            throw std::invalid_argument("unexpected track fields");
        const auto& space = input.at("colorSpace");
        if (space != "srgb" && space != "linear") throw std::invalid_argument("unknown color space");
        if (!input.at("loop").is_boolean()) throw std::invalid_argument("expected boolean loop flag");
        const auto offset = input.contains("offsetSeconds") ? number(input.at("offsetSeconds"), -86400, 86400) : 0.;
        return ToonEmissionTrack(parseCurve(input), space == "srgb", input.at("loop").get<bool>(), offset);
    } catch (const Json::exception& e) {
        throw std::invalid_argument(prefix + e.what());
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument(prefix + e.what());
    }
}

ToonEmissionTrack::Color ToonEmissionTrack::sample(double seconds) const {
    if (!std::isfinite(seconds)) throw std::invalid_argument("Nonfinite material presentation time");
    const double local = seconds + offset_;
    double time = loop_ ? std::fmod(local, duration_) : std::clamp(local, 0., duration_);
    if (time < 0) time += duration_;
    const auto rgb = curve_.sample(static_cast<float>(time));
    // Slopes belong to the authored color space. Convert only after interpolation.
    StylizedToon::Color value{};
    for (unsigned i = 0; i != 3; ++i) value[i] = std::clamp(rgb[i], 0.F, 1.F);
    if (srgb_) value = toonLinearColor(value);
    return {value[0], value[1], value[2]};
}

} // namespace azurerender

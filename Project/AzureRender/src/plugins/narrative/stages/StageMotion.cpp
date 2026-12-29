#include "StageRig.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

float component(const Json& fields, const std::string& key, float fallback) {
    if (!fields.contains(key)) return fallback;
    const auto& value = fields.at(key);
    if (!value.is_number() || !std::isfinite(value.get<float>()) || std::abs(value.get<float>()) > 10000)
        throw std::invalid_argument("Invalid motion component " + key);
    return value.get<float>();
}

float lerp(float a, float b, float t) { return a + (b-a)*t; }
} // namespace

RigPose RigPose::parse(const Json& fields) {
    RigPose pose;
    for (const auto& [id,value] : fields.items())
        if (id != "target" && id != "time" && id != "x" && id != "y" && id != "z" && id != "yaw" && id != "scale")
            throw std::invalid_argument("Unknown transform channel " + id);
    pose.offset = {component(fields,"x",0),component(fields,"y",0),component(fields,"z",0)};
    pose.yaw = component(fields,"yaw",0);
    pose.scale = component(fields,"scale",1);
    if (pose.scale < .001F || pose.scale > 100) throw std::invalid_argument("Invalid stage scale");
    return pose;
}

StageMotion::StageMotion(const Json& value) {
    const auto& rows = value.at("keys");
    if (!rows.is_array() || rows.empty() || rows.size() > 256)
        throw std::invalid_argument("Expected one to 256 motion keys");
    for (const auto& field : value.items())
        if (field.key() != "trigger" && field.key() != "keys")
            throw std::invalid_argument("Unknown motion field " + field.key());
    for (const auto& key : rows) {
        const auto& time = key.at("time");
        if (!time.is_number() || !std::isfinite(time.get<double>()) || time > 86400 || key.contains("target") ||
            (keys_.empty() ? time != 0 : time <= keys_.back().time))
            throw std::invalid_argument("Motion keys must start at zero and increase strictly");
        keys_.push_back({time.get<double>(),RigPose::parse(key)});
    }
    if (value.contains("trigger")) {
        trigger_ = value.at("trigger").get<std::string>();
        if (!gameplay::identifier(trigger_)) throw std::invalid_argument("Invalid animation trigger");
    }
}

RigPose StageMotion::at(double seconds) const {
    const auto next = std::upper_bound(keys_.begin(),keys_.end(),seconds,
        [](double when,const Key& key) { return when < key.time; });
    if (next == keys_.begin()) return keys_.front().pose;
    if (next == keys_.end()) return keys_.back().pose;
    const auto& left = *std::prev(next);
    const auto t = static_cast<float>((seconds-left.time)/(next->time-left.time));
    RigPose result;
    for (std::size_t i = 0; i < result.offset.size(); ++i)
        result.offset[i] = lerp(left.pose.offset[i],next->pose.offset[i],t);
    result.yaw = lerp(left.pose.yaw,next->pose.yaw,t);
    result.scale = lerp(left.pose.scale,next->pose.scale,t);
    return result;
}
} // namespace azurerender::narrative

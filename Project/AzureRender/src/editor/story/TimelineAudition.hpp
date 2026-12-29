#pragma once

#include "runtime/AudioRuntime.hpp"
#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace azurerender {
class EditorContext;

namespace story {
// Small local clips can show their actual peak envelope without a device.
// Longer sources retain a gain automation lane and use the streaming mixer.
nlohmann::json timelineClip(const EditorContext& context, const std::string& entity);

// Isolated from Play. The timeline owns this transport only while advancing.
// It never invokes scripts or writes to the scene, mixer components or saves.
class TimelineAudition {
public:
    TimelineAudition(const EditorContext& context, const nlohmann::json& node, bool device = true);
    unsigned present(double seconds);
    double energy() const { return energy_; }
    bool hasDevice() const { return audio_.hasDevice(); }

private:
    struct Clip {
        AudioRuntime::Handle handle;
        bool loop;
        double offset, length;
        float gain;
        double cue = -1;
        bool bounded = false;
    };
    AudioRuntime audio_;
    nlohmann::json cues_;
    std::map<std::string, Clip> clips_;
    double last_ = -1, energy_ = 0;
};
} // namespace story
} // namespace azurerender

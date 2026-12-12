#pragma once
#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <vector>
#include <optional>
#include <set>
#include "animation/AnimationGraph.hpp"
#include "animation/InertializationRequest.hpp"
#include "animation/LocomotionBlend.hpp"
#include "animation/MaskedAnimation.hpp"
namespace azurerender {
void validateAnimationClipLayerTimes(const nlohmann::json& layerTimes);

class AnimationStateMachine {
public:
    static AnimationStateMachine parse(const nlohmann::json& document);
    std::vector<nlohmann::json> takeEvents() {
        std::vector<nlohmann::json> result;
        result.swap(eventQueue_);
        return result;
    }
    bool usesGraph() const noexcept { return graph_.has_value(); }
    InertializationRequest inertialization() const noexcept { return inertia_; }
    bool hasParameter(const std::string& name) const;
    bool parameterMatches(const std::string& name, const std::string& type) const {
        return graph_ ? graph_->parameterMatches(name, type) : type == "bool" && hasParameter(name);
    }
    void set(const std::string& name, bool value);
    void set(const std::string& name, int value) { graph().set(name, value); }
    void set(const std::string& name, float value) { graph().set(name, value); }
    void set(const std::string& name, double value) { graph().set(name, value); }
    void trigger(const std::string& name) { graph().trigger(name); }
    void setParameters(const nlohmann::json& values) { graph().setParameters(values); }
    std::vector<AnimationClipSample> samples() const {
        return graph_ ? graph_->samples() : std::vector<AnimationClipSample>{};
    }
    void bindSkeleton(const std::vector<std::string>& paths);
    void select(const std::string& state, double blendSeconds = 0);
    // v6 parameter edges publish automatically. A later timed edge sets its own policy.
    bool advance(double delta, double playbackRate = 1);
    const std::string& state() const noexcept { return state_; }
    std::uint32_t clip() const { return states_.at(state_).clip; }
    double time() const noexcept { return time_; }
    bool loop() const { return states_.at(state_).loop; }
    std::uint32_t previousClip() const { return states_.at(previous_.empty() ? state_ : previous_).clip; }
    double previousTime() const { return previousTime_; }
    bool previousLoop() const { return states_.at(previous_.empty() ? state_ : previous_).loop; }
    float blend() const { return duration_ > 0 ? static_cast<float>(std::min(elapsed_ / duration_, 1.0)) : 1.0F; }
    const std::optional<LocomotionBlendProfile>& locomotionProfile() const noexcept { return locomotion_; }
    const std::vector<AnimationClipLayerFrame>& clipLayers() const noexcept { return clipLayers_; }
    std::vector<AnimationClipLayerFrame> presentationClipLayers(const nlohmann::json* layerTimes) const;
private:
    AnimationGraph& graph();
    std::optional<AnimationGraph> graph_;
    InertializationRequest inertia_;
    struct Event { double seconds; nlohmann::json data; };
    struct EventTrack { double duration; std::vector<Event> events; };
    void gatherEvents(double from, double to);
    std::map<std::uint32_t, EventTrack> eventTracks_;
    std::vector<nlohmann::json> eventQueue_;
    bool eventEntry_ = true;
    void selectState(const std::string& state, double blendSeconds);
    struct State { std::uint32_t clip; bool loop; };
    struct Transition { std::string from, to, parameter; bool value; double blendSeconds; };
    std::map<std::string, State> states_;
    std::optional<LocomotionBlendProfile> locomotion_;
    std::vector<AnimationClipLayerFrame> clipLayers_;
    std::vector<Transition> transitions_;
    std::map<std::string, bool> parameters_;
    std::string state_;
    double time_ = 0;
    std::string previous_;
    std::string pending_;
    double pendingDuration_ = 0;
    double previousTime_ = 0, duration_ = 0, elapsed_ = 0;
    struct TimedTransition { std::string to; double afterSeconds, blendSeconds, startSeconds; bool publishState; };
    std::map<std::string, TimedTransition> timeline_;
    struct Branch { TimedTransition transition; bool once; };
    std::set<std::string> signals_;
    std::map<std::string, std::map<std::string, Branch>> branches_;
    std::string signal_;
    bool freshSignal_ = false;
};
}

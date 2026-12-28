#pragma once
#include <nlohmann/json.hpp>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <optional>
#include <set>
#include "animation/AnimationGraph.hpp"
#include "animation/InertializationRequest.hpp"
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
    // Compatibility query for tools and scripts that bind declared graph inputs.
    bool usesGraph() const noexcept { return graph_.typedInputs(); }
    bool reportsDominantSample() const noexcept { return graph_.reportsDominantSample(); }
    InertializationRequest inertialization() const noexcept { return inertia_; }
    bool hasParameter(const std::string& name) const { return graph_.hasParameter(name); }
    bool parameterMatches(const std::string& name, const std::string& type) const {
        return graph_.parameterMatches(name, type);
    }
    void set(const std::string& name, bool value) { graph_.set(name, value); }
    void set(const std::string& name, int value) { graph_.set(name, value); }
    void set(const std::string& name, float value) { graph_.set(name, value); }
    void set(const std::string& name, double value) { graph_.set(name, value); }
    void trigger(const std::string& name) { graph_.trigger(name); }
    void setParameters(const nlohmann::json& values) { graph_.setParameters(values); }
    static void setLinkedParameters(const std::vector<std::reference_wrapper<AnimationStateMachine>>& group,
                                    const nlohmann::json& values);
    std::vector<AnimationClipSample> samples() const { return graph_.samples(); }
    void bindSkeleton(const std::vector<std::string>& paths);
    void bindLayerModel(const LoadedAsset& model);
    void select(const std::string& state, double blendSeconds = 0);
    // A cut restarts only the base motion. Layer clocks stay independent.
    void playFromStart(const std::string& state, const nlohmann::json& parameters);
    // v6 parameter edges publish automatically. A later timed edge sets its own policy.
    bool advance(double delta, double playbackRate = 1, std::optional<double> speed = std::nullopt);
    const std::string& state() const noexcept { return state_; }
    std::uint32_t clip() const { return graph_.clip(state_); }
    double time() const noexcept { return time_; }
    bool loop() const { return graph_.loop(state_); }
    std::uint32_t previousClip() const { return graph_.clip(previous_.empty() ? state_ : previous_); }
    double previousTime() const { return previousTime_; }
    bool previousLoop() const { return graph_.loop(previous_.empty() ? state_ : previous_); }
    float blend() const { return duration_ > 0 ? static_cast<float>(std::min(elapsed_ / duration_, 1.0)) : 1.0F; }
    const auto& locomotionProfile() const noexcept { return graph_.locomotionProfile(); }
    const std::vector<AnimationClipLayerFrame>& clipLayers() const noexcept { return clipLayers_; }
    std::vector<AnimationClipLayerFrame> presentationClipLayers(const nlohmann::json* layerTimes) const;
private:
    AnimationGraph graph_;
    bool queueInterruptions_ = false;
    InertializationRequest inertia_;
    struct Event { double seconds; nlohmann::json data; };
    struct EventTrack { double duration; std::vector<Event> events; };
    void gatherEvents(double from, double to);
    std::map<std::uint32_t, EventTrack> eventTracks_;
    std::vector<nlohmann::json> eventQueue_;
    bool eventEntry_ = true;
    void selectState(const std::string& state, double blendSeconds, bool restart = false);
    void readGraphLayers(const nlohmann::json&);
    void refreshLayerFrame(std::size_t index);
    bool layered_ = false;
    std::vector<AnimationStateMachine> graphLayers_;
    std::vector<AnimationClipLayerFrame> clipLayers_;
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

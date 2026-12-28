#pragma once

#include "animation/AnimationClipSample.hpp"
#include "animation/BlendSpace.hpp"
#include "animation/LocomotionBlend.hpp"
#include <map>
#include <optional>
#include <variant>

namespace azurerender {

// One independent evaluator per player. Its only inputs are the compiled document,
// selected state, parameter values and clocks supplied by AnimationStateMachine.
class AnimationGraph {
public:
    struct Edge {
        std::string to;
        double blendSeconds;
        double afterSeconds = 0, startSeconds = 0;
    };

    AnimationGraph() = default;
    explicit AnimationGraph(const nlohmann::json& document);
    bool hasState(const std::string& name) const { return motions_.count(name) != 0; }
    std::size_t size() const { return motions_.size(); }
    std::uint32_t clip(const std::string& name) const { return motions_.at(name).clip; }
    bool loop(const std::string& name) const { return motions_.at(name).loop; }
    bool typedInputs() const noexcept { return typedInputs_; }
    bool reportsDominantSample() const noexcept { return typedInputs_ || speed_.has_value(); }
    const auto& locomotionProfile() const noexcept { return locomotion_; }
    void bindSpeed(std::optional<double> speed);
    bool hasParameter(const std::string& name) const;
    bool parameterMatches(const std::string& name, const std::string& type) const;
    void setParameters(const nlohmann::json& values);
    void set(const std::string& name, const nlohmann::json& value);
    void trigger(const std::string& name);
    std::optional<Edge> transition(const std::string& from, double now = 0, double until = 0);
    void enter(const std::string& state, double duration);
    void advance(double clipDelta, double time, double blend, double wallDelta = 0);
    std::vector<AnimationClipSample> samples() const;

private:
    friend class AnimationStateMachine;
    // All sibling evaluators inherit the same immutable declaration table.
    void snapshotInputs(const AnimationGraph& root);
    void mergeConsumedTriggers(const AnimationGraph& child);
    enum class Type { Float, Int, Bool, Trigger };
    enum class Op { Equal, NotEqual, Greater, GreaterEqual, Less, LessEqual };
    using Value = std::variant<float, int, bool>;
    struct Parameter {
        Type type;
        Value value;
        // Nonzero only for a typed visibility selector.
        unsigned choiceCount = 0;
        Value checked(const std::string& name, const nlohmann::json& input) const;
        unsigned selection() const;
    };
    struct Condition {
        std::string parameter;
        Op op;
        Value value;
    };
    struct Rule {
        Edge edge;
        bool any;
        std::vector<Condition> conditions;
        bool repeatExit = false;
    };
    struct Motion {
        std::uint32_t clip;
        bool loop;
        double duration, phaseOffset;
        std::string timeParameter;
        std::string group;
        std::optional<BlendSpace> space;
    };
    struct Clock {
        double phase = 0, frequency = 0;
    };
    struct Sample {
        AnimationClipSample clip;
        std::string group;
        double offset;
        std::string timeParameter;
        bool target = false;
    };

    static Value readValue(const std::string& name, Type type, const nlohmann::json& value);
    const Parameter& parameter(const std::string& name) const;
    void readRule(const nlohmann::json& row);
    bool typedInputs_ = false;
    std::optional<LocomotionBlendProfile> locomotion_;
    std::optional<double> speed_;
    LocomotionBlendState stride_;
    std::map<std::string, Parameter> parameters_;
    std::map<std::string, std::vector<Rule>> rules_;
    std::map<std::string, Motion> motions_;
    std::map<std::string, Clock> clocks_;
    std::string state_;
    std::vector<Sample> outgoing_, output_;
};

}

#pragma once

#include "animation/AnimationClipSample.hpp"
#include "animation/BlendSpace.hpp"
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
    };

    explicit AnimationGraph(const nlohmann::json& document);
    bool hasParameter(const std::string& name) const;
    bool parameterMatches(const std::string& name, const std::string& type) const;
    void setParameters(const nlohmann::json& values);
    void set(const std::string& name, const nlohmann::json& value);
    void trigger(const std::string& name);
    std::optional<Edge> transition(const std::string& from);
    void enter(const std::string& state, double duration);
    void advance(double clipDelta, double time, double blend);
    std::vector<AnimationClipSample> samples() const;

private:
    enum class Type { Float, Int, Bool, Trigger };
    enum class Op { Equal, NotEqual, Greater, GreaterEqual, Less, LessEqual };
    using Value = std::variant<float, int, bool>;
    struct Parameter {
        Type type;
        Value value;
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
    };
    struct Motion {
        std::uint32_t clip;
        bool loop;
        double duration, phaseOffset;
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
        bool target = false;
    };

    static Value readValue(const std::string& name, Type type, const nlohmann::json& value);
    const Parameter& parameter(const std::string& name) const;
    void readRule(const nlohmann::json& row);
    std::map<std::string, Parameter> parameters_;
    std::map<std::string, std::vector<Rule>> rules_;
    std::map<std::string, Motion> motions_;
    std::map<std::string, Clock> clocks_;
    std::string state_;
    std::vector<Sample> outgoing_, output_;
};

}

#include "animation/AnimationGraph.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace azurerender {

AnimationGraph::Value AnimationGraph::readValue(const std::string& name, Type type, const nlohmann::json& value) {
    switch (type) {
    case Type::Float:
        if (value.is_number() && std::abs(value.get<double>()) <= std::numeric_limits<float>::max())
            return value.get<float>();
        break;
    case Type::Int:
        if (value.is_number_integer() && value.get<double>() >= std::numeric_limits<int>::min() &&
            value.get<double>() <= std::numeric_limits<int>::max())
            return value.get<int>();
        break;
    case Type::Bool:
    case Type::Trigger:
        if (value.is_boolean()) return value.get<bool>();
        break;
    }
    throw std::invalid_argument("Invalid animation parameter value or type: " + name);
}

AnimationGraph::AnimationGraph(const nlohmann::json& document) {
    const auto version = document.at("schemaVersion").get<int>();
    typedInputs_ = version == 6 || version == 7;
    if (!typedInputs_ && document.contains("parameters"))
        throw std::invalid_argument("Typed parameters require animation graph version six");
    if (version == 2 || (version >= 3 && document.contains("locomotion")))
        locomotion_ = locomotionBlendProfileFromJson(document.at("locomotion"));
    else if (document.contains("locomotion"))
        throw std::invalid_argument("Locomotion requires animation graph version two or later");
    const auto empty = nlohmann::json::array();
    const auto& rows = typedInputs_ ? document.at("parameters") : empty;
    if (!rows.is_array() || rows.size() > 128) throw std::invalid_argument("Expected up to 128 animation parameters");
    for (const auto& row : rows) {
        const auto name = row.at("name").get<std::string>();
        const auto kind = row.at("type").get<std::string>();
        Type type;
        if (kind == "float") type = Type::Float;
        else if (kind == "int") type = Type::Int;
        else if (kind == "bool") type = Type::Bool;
        else if (kind == "trigger") type = Type::Trigger;
        else throw std::invalid_argument("Unknown animation parameter type: " + kind);
        const auto initial = type == Type::Trigger && !row.contains("default")
            ? Value{false} : readValue(name, type, row.at("default"));
        if (name.empty() || name.size() > 64 || (type == Type::Trigger && std::get<bool>(initial)) ||
            !parameters_.emplace(name, Parameter{type, initial}).second)
            throw std::invalid_argument("Invalid or duplicate animation parameter: " + name);
    }
    const auto& states = document.at("states");
    if (!states.is_array() || states.empty() || states.size() > 4096)
        throw std::invalid_argument("Expected one to 4096 animation states");
    for (const auto& row : states) {
        if (!typedInputs_ && (row.contains("blendSpace") || row.contains("syncGroup")))
            throw std::invalid_argument("Blend spaces and sync groups require animation graph version six");
        const auto name = row.at("name").get<std::string>();
        const auto& clip = row.at("clip");
        if (name.empty() || !clip.is_number_integer() || clip.get<std::int64_t>() < 0 ||
            clip.get<std::uint64_t>() > UINT32_MAX)
            throw std::invalid_argument("Invalid animation state: " + name);
        Motion motion{clip.get<std::uint32_t>(), row.value("loop", true), typedInputs_ ? row.value("duration", 0.) : 0.,
                      typedInputs_ ? row.value("phaseOffset", 0.) : 0., row.value("timeParameter", std::string()),
                      row.value("syncGroup", std::string()), std::nullopt};
        if (row.contains("syncGroup") && (motion.group.empty() || motion.group.size() > 64))
            throw std::invalid_argument("Invalid animation sync group: " + name);
        if (row.contains("timeParameter") &&
            (!typedInputs_ || motion.timeParameter.empty() || motion.timeParameter.size() > 64 || motion.loop ||
             !parameterMatches(motion.timeParameter, "float") || row.contains("syncGroup") ||
             row.contains("blendSpace")))
            throw std::invalid_argument("A keyed animation state needs a nonlooping float time parameter: " + name);
        if (row.contains("blendSpace")) {
            motion.space.emplace(row.at("blendSpace"));
            const auto& space = *motion.space;
            if (parameter(space.xAxis()).type != Type::Float ||
                (!space.yAxis().empty() && parameter(space.yAxis()).type != Type::Float))
                throw std::invalid_argument("Blend axes require float parameters: " + name);
            if (row.contains("duration") || row.contains("phaseOffset"))
                throw std::invalid_argument("Blend sample durations and phases belong to samples: " + name);
            // Private group names cannot collide with declared groups.
            motion.group = motion.group.empty() ? "local/" + name : "shared/" + motion.group;
        } else {
            if (!motion.group.empty()) motion.group = "shared/" + motion.group;
            if (typedInputs_ && (row.contains("duration") || !motion.group.empty() || !motion.timeParameter.empty()) &&
                !(motion.duration >= .01 && motion.duration <= 600))
                throw std::invalid_argument("Invalid state clip duration: " + name);
            if (!(motion.phaseOffset >= 0 && motion.phaseOffset < 1) ||
                (typedInputs_ && row.contains("phaseOffset") && motion.group.empty()))
                throw std::invalid_argument("Invalid state sync phase: " + name);
        }
        if (!motion.group.empty()) {
            if (!motion.loop) throw std::invalid_argument("A synchronized animation must loop: " + name);
            clocks_.try_emplace(motion.group);
        }
        if (!motions_.emplace(name, std::move(motion)).second)
            throw std::invalid_argument("Duplicate animation state: " + name);
    }
    const auto& transitions = document.at("transitions");
    if (!transitions.is_array() || transitions.size() > 4096)
        throw std::invalid_argument("Expected up to 4096 animation transitions");
    for (const auto& row : transitions) readRule(row);
}

bool AnimationGraph::hasParameter(const std::string& name) const {
    return parameters_.count(name) != 0;
}

bool AnimationGraph::parameterMatches(const std::string& name, const std::string& type) const {
    const auto item = parameters_.find(name);
    if (item == parameters_.end()) return false;
    switch (item->second.type) {
    case Type::Float: return type == "float";
    case Type::Int: return type == "int";
    case Type::Bool: return type == "bool";
    case Type::Trigger: return type == "trigger";
    }
    return false;
}

const AnimationGraph::Parameter& AnimationGraph::parameter(const std::string& name) const {
    const auto it = parameters_.find(name);
    if (it == parameters_.end()) throw std::invalid_argument("Unknown animation parameter: " + name);
    return it->second;
}

AnimationGraph::Value AnimationGraph::Parameter::checked(const std::string& name, const nlohmann::json& input) const {
    auto parsed = readValue(name, type, input);
    if (choiceCount && (type == Type::Int ? static_cast<unsigned>(std::get<int>(parsed)) >= choiceCount
                                         : input < 0 || input > 1))
        throw std::invalid_argument("Visibility choice is outside the declared table: " + name);
    return parsed;
}

unsigned AnimationGraph::Parameter::selection() const {
    if (type == Type::Int) return static_cast<unsigned>(std::get<int>(value));
    // Normalized cell centres are also used by imported stepped curves.
    return std::min(choiceCount - 1U, static_cast<unsigned>(std::get<float>(value) * static_cast<float>(choiceCount)));
}

void AnimationGraph::set(const std::string& name, const nlohmann::json& value) {
    const auto type = parameter(name).type;
    if ((type == Type::Float && !value.is_number_float()) || type == Type::Trigger)
        throw std::invalid_argument("Animation setter does not match parameter type: " + name);
    parameters_.at(name).value = parameter(name).checked(name, value);
}

void AnimationGraph::setParameters(const nlohmann::json& values) {
    if (!typedInputs_) throw std::invalid_argument("Typed animation inputs require graph version six");
    if (!values.is_object() || values.size() > parameters_.size())
        throw std::invalid_argument("Expected named animation parameters");
    // Validate the whole patch before publishing even one input.
    std::vector<std::pair<Parameter*, Value>> patches;
    for (const auto& [name, value] : values.items()) {
        const auto parsed = parameter(name).checked(name, value);
        patches.emplace_back(&parameters_.at(name), parsed);
    }
    for (const auto& patch : patches) patch.first->value = patch.second;
}

void AnimationGraph::trigger(const std::string& name) {
    if (parameter(name).type != Type::Trigger)
        throw std::invalid_argument("Expected an animation trigger: " + name);
    parameters_.at(name).value = true;
}

void AnimationGraph::snapshotInputs(const AnimationGraph& root) {
    auto input = root.parameters_.begin();
    for (auto& item : parameters_) item.second.value = (input++)->second.value;
}

void AnimationGraph::mergeConsumedTriggers(const AnimationGraph& child) {
    auto input = child.parameters_.begin();
    for (auto& item : parameters_) {
        if (item.second.type == Type::Trigger && !std::get<bool>(input->second.value))
            item.second.value = false;
        ++input;
    }
}

void AnimationGraph::readRule(const nlohmann::json& row) {
    const auto from = row.at("from").get<std::string>();
    // Import implicit boolean inputs directly into the compiled rule table.
    if (!typedInputs_) {
        const auto name = row.at("parameter").get<std::string>();
        Edge edge{row.at("to").get<std::string>(), row.value("blendSeconds", 0.)};
        if (name.empty() || !hasState(from) || !hasState(edge.to) ||
            !(edge.blendSeconds >= 0 && edge.blendSeconds <= 10))
            throw std::invalid_argument("Invalid animation transition from: " + from);
        parameters_.try_emplace(name, Parameter{Type::Bool, false});
        rules_[from].push_back({std::move(edge), false, {{name, Op::Equal, row.at("value").get<bool>()}}});
        return;
    }
    const auto match = row.value("match", std::string("all"));
    Rule rule{{row.at("to").get<std::string>(), row.value("blendSeconds", 0.),
               row.value("afterSeconds", 0.), row.value("startSeconds", 0.)}, match == "any", {}};
    const auto& conditions = row.at("conditions");
    if (row.contains("repeatExit")) {
        if (!row.at("repeatExit").is_boolean())
            throw std::invalid_argument("Expected a boolean animation exit policy");
        rule.repeatExit = row.at("repeatExit").get<bool>();
    }
    if (!motions_.count(from) || !motions_.count(rule.edge.to) || from == rule.edge.to ||
        (rule.repeatExit && (!motions_.at(from).loop || !motions_.at(from).group.empty() ||
                            !(rule.edge.afterSeconds < motions_.at(from).duration))) ||
        (row.contains("afterSeconds") && !row.at("afterSeconds").is_number()) ||
        (row.contains("startSeconds") && !row.at("startSeconds").is_number()) ||
        !(rule.edge.afterSeconds >= 0 && rule.edge.afterSeconds <= 600) ||
        !(rule.edge.startSeconds >= 0 && rule.edge.startSeconds <= 600) ||
        (rule.edge.startSeconds > 0 && !motions_.at(rule.edge.to).group.empty()) ||
        !(rule.edge.blendSeconds >= 0 && rule.edge.blendSeconds <= 10) || (!rule.any && match != "all") ||
        !conditions.is_array() || conditions.empty() || conditions.size() > 32)
        throw std::invalid_argument("Invalid animation transition from: " + from);
    for (const auto& test : conditions) {
        const auto name = test.at("parameter").get<std::string>();
        const auto type = parameter(name).type;
        const auto op = test.value("op", std::string("=="));
        Op operation;
        if (op == "==") operation = Op::Equal;
        else if (op == "!=") operation = Op::NotEqual;
        else if (op == ">") operation = Op::Greater;
        else if (op == ">=") operation = Op::GreaterEqual;
        else if (op == "<") operation = Op::Less;
        else if (op == "<=") operation = Op::LessEqual;
        else throw std::invalid_argument("Unknown animation comparison: " + op);
        auto value = type == Type::Trigger && !test.contains("value") ? Value{true}
            : readValue(name, type, test.at("value"));
        if ((type == Type::Trigger && (operation != Op::Equal || !std::get<bool>(value))) ||
            (type == Type::Bool && operation != Op::Equal && operation != Op::NotEqual))
            throw std::invalid_argument("Invalid animation comparison: " + name);
        rule.conditions.push_back({name, operation, value});
    }
    rules_[from].push_back(std::move(rule));
}

std::optional<AnimationGraph::Edge> AnimationGraph::transition(const std::string& from, double now, double until) {
    const auto found = rules_.find(from);
    if (found == rules_.end()) return std::nullopt;
    const auto passes = [&](const Condition& condition) {
        const auto& value = parameter(condition.parameter).value;
        switch (condition.op) {
        case Op::Equal: return value == condition.value;
        case Op::NotEqual: return value != condition.value;
        case Op::Greater: return value > condition.value;
        case Op::GreaterEqual: return value >= condition.value;
        case Op::Less: return value < condition.value;
        case Op::LessEqual: return value <= condition.value;
        }
        return false;
    };
    // Pick the first reachable boundary. Equal times preserve document order.
    // A losing rule must not consume a trigger needed by another rule.
    const Rule* selected = nullptr;
    double selectedTime = 0;
    for (const auto& rule : found->second) {
        double ready = rule.edge.afterSeconds;
        if (rule.repeatExit) {
            // A missed gate opens only on the next crossing, even when a single
            // update spans many loops. Entry at zero is the one inclusive start.
            const double period = motions_.at(from).duration;
            if (now > 0 && now >= ready) {
                const double next = std::floor((now - ready) / period) + 1;
                ready = std::fma(next, period, ready);
                if (ready <= now) ready += period;
                if (ready <= now) continue;
            }
            if (ready > until && until > now && ready - until <= 1e-12 * std::max(1., ready))
                ready = until;
        } else ready = std::max(now, ready);
        if (ready > until || (selected && ready >= selectedTime)) continue;
        const auto& tests = rule.conditions;
        const bool matches = rule.any ? std::any_of(tests.begin(), tests.end(), passes)
                                      : std::all_of(tests.begin(), tests.end(), passes);
        if (!matches) continue;
        selected = &rule;
        selectedTime = ready;
        if (ready == now) break;
    }
    if (!selected) return std::nullopt;
    for (const auto& condition : selected->conditions) {
        if (selected->any && !passes(condition)) continue;
        auto& input = parameters_.at(condition.parameter);
        if (input.type == Type::Trigger) input.value = false;
        if (selected->any) break;
    }
    auto edge = selected->edge;
    if (selected->repeatExit) edge.afterSeconds = selectedTime;
    return edge;
}

void AnimationGraph::enter(const std::string& state, double duration) {
    if (!motions_.count(state)) throw std::invalid_argument("Unknown animation state: " + state);
    if (duration > 0) outgoing_ = output_;
    else outgoing_.clear();
    state_ = state;
    advance(0, 0, outgoing_.empty() ? 1 : 0);
}

void AnimationGraph::bindSpeed(std::optional<double> speed) {
    if (!locomotion_ || typedInputs_) return;
    if (speed && (!std::isfinite(*speed) || *speed < 0))
        throw std::invalid_argument("Invalid locomotion speed");
    speed_ = speed;
    if (!speed_) stride_ = {};
}

void AnimationGraph::advance(double clipDelta, double time, double blend, double wallDelta) {
    const auto& motion = motions_.at(state_);
    if (blend >= 1) outgoing_.clear();
    output_.clear();
    // Snapshot weights at interruption, but keep the outgoing clocks live.
    // A shared phase advances only once even if many samples use the group.
    if (speed_) {
        // Distance-driven gait owns its phase, including idle and speed smoothing.
        outgoing_.clear();
        blend = 1;
        for (const auto& item : evaluateLocomotion(*locomotion_, *speed_, wallDelta, stride_).samples)
            output_.push_back({item, {}, 0, {}});
    } else if (motion.space) {
        const auto& space = *motion.space;
        const auto axis = [&](const std::string& name) { return std::get<float>(parameter(name).value); };
        const auto weights = space.evaluate(axis(space.xAxis()), space.yAxis().empty() ? 0 : axis(space.yAxis()));
        double frequency = 0;
        for (const auto& item : weights) {
            const auto& point = space.point(item.index);
            frequency += item.weight / point.duration;
            if (item.weight > 0)
                output_.push_back({{point.clip, 0, static_cast<float>(item.weight), true, point.duration},
                                   motion.group, point.phaseOffset, {}});
        }
        clocks_.at(motion.group).frequency = frequency;
    } else {
        output_.push_back({{motion.clip, time, 1, motion.loop, motion.duration},
                           motion.group, motion.phaseOffset, motion.timeParameter});
        if (!motion.group.empty()) clocks_.at(motion.group).frequency = 1. / motion.duration;
    }

    const auto step = [&](const std::string& name) {
        auto& clock = clocks_.at(name);
        clock.phase = std::fmod(clock.phase + std::fmod(clipDelta * clock.frequency, 1.), 1.);
    };
    if (!motion.group.empty()) step(motion.group);
    for (auto it = outgoing_.begin(); it != outgoing_.end(); ++it) {
        if (!it->timeParameter.empty()) continue;
        if (it->group.empty()) it->clip.time += clipDelta;
        else if (it->group != motion.group && std::none_of(outgoing_.begin(), it,
                     [&](const Sample& prior) { return prior.group == it->group; }))
            step(it->group);
    }
    // Preserve source order for the quaternion hemisphere reference.
    output_.insert(output_.begin(), outgoing_.begin(), outgoing_.end());
    for (std::size_t i = 0; i < output_.size(); ++i) {
        auto& sample = output_[i];
        if (!sample.timeParameter.empty()) {
            const auto input = std::get<float>(parameter(sample.timeParameter).value);
            sample.clip.time = std::clamp(input, 0.F, 1.F) * sample.clip.duration;
        } else if (!sample.group.empty()) {
            const double phase = clocks_.at(sample.group).phase;
            sample.clip.time = std::fmod(phase + sample.offset, 1.) * sample.clip.duration;
        }
        sample.target = i >= outgoing_.size();
        sample.clip.weight *= static_cast<float>(sample.target ? blend : 1 - blend);
    }
    output_.erase(std::remove_if(output_.begin(), output_.end(),
        [](const Sample& sample) { return sample.clip.weight <= 0; }), output_.end());
    // Identical synchronized samples can be coalesced without changing the pose.
    for (std::size_t i = 0; i < output_.size(); ++i) {
        auto& a = output_[i];
        for (std::size_t j = i + 1; j < output_.size();) {
            const auto& b = output_[j];
            if (a.clip.clip == b.clip.clip && a.clip.time == b.clip.time && a.group == b.group &&
                a.timeParameter == b.timeParameter && a.offset == b.offset &&
                a.clip.duration == b.clip.duration && a.clip.loop == b.clip.loop) {
                a.clip.weight += b.clip.weight;
                a.target |= b.target;
                output_.erase(output_.begin() + j);
            } else ++j;
        }
    }
    // Preserve all target samples, even on the first tick of a very slow
    // fade. Redistribute only the discarded tail among the other sources.
    double dropped = 0;
    while (output_.size() > 32) {
        const auto least = std::min_element(output_.begin(), output_.end(), [](const Sample& a, const Sample& b) {
            return a.target != b.target ? !a.target : a.clip.weight < b.clip.weight;
        });
        dropped += least->clip.weight;
        output_.erase(least);
    }
    if (dropped > 0) {
        double retained = 0;
        for (const auto& sample : output_) if (!sample.target) retained += sample.clip.weight;
        for (auto& sample : output_) if (!sample.target)
            sample.clip.weight = static_cast<float>(sample.clip.weight * (1 + dropped / retained));
    }
    double total = 0;
    for (const auto& sample : output_) total += sample.clip.weight;
    for (auto& sample : output_) sample.clip.weight = static_cast<float>(sample.clip.weight / total);
}

std::vector<AnimationClipSample> AnimationGraph::samples() const {
    std::vector<AnimationClipSample> result;
    result.reserve(output_.size());
    for (const auto& sample : output_) result.push_back(sample.clip);
    return result;
}

}

#pragma once

#include "NarrativeCommandRegistry.hpp"
#include "VariableOps.hpp"
#include <memory>
#include <optional>

namespace azurerender::narrative {

struct Destination {
    std::string node, input;
};

struct Choice {
    std::string id, text;
    VariableOps when, changes;
    Destination target;
};

struct Invocation {
    std::string type;
    nlohmann::json parameters;
};

struct Cue {
    std::string id;
    double time = 0;
    Invocation action;
};

struct Instruction {
    std::string id, speaker, text;
    double duration = 0;
    VariableOps changes;
    std::optional<Destination> next;
    std::vector<Choice> choices;
    std::vector<Cue> cues;
    std::optional<Invocation> command;
    std::map<std::string,Destination> routes;
    bool ending = false;
};

// Owns the compiled control flow, immutable command catalog and variable types.
// Stage resources, scripts, presentation bindings and execution state live elsewhere.
class NarrativeProgram final {
public:
    using Json = nlohmann::json;
    using Catalog = std::shared_ptr<const NarrativeCommandRegistry>;

    // Drafts allow unfinished exits while wiring the graph. Only complete
    // programs may be executed or restored.
    enum class Mode { Playback, Draft };
    NarrativeProgram(const Json& graph, Catalog catalog, Mode mode = Mode::Playback);
    bool playable() const noexcept { return playable_; }
    const auto& id() const noexcept { return id_; }
    std::uint32_t revision() const noexcept { return revision_; }
    const auto& start() const noexcept { return start_; }
    const auto& instructions() const noexcept { return instructions_; }
    const auto& catalog() const noexcept { return *catalog_; }
    const auto& fields() const noexcept { return fields_; }
    const Instruction& instruction(const std::string& id) const;
    Destination entry(const std::string& node, const std::string& input = {}) const;
private:
    std::string id_;
    std::uint32_t revision_{};
    Catalog catalog_;
    bool playable_ = false;
    std::shared_ptr<const gameplay::TypedFields> fields_;
    std::map<std::string,Instruction> instructions_;
    Destination start_;
};

} // namespace azurerender::narrative

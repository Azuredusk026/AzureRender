#pragma once

#include "NarrativeExecutor.hpp"

namespace azurerender::narrative {

// A stage sample borrows immutable program data. Actions are ordered and
// use absolute node-local time. Re-sampling the same instant has no side effects.
struct StageAction {
    const std::string& handler;
    const nlohmann::json& parameters;
    std::string input;
    double time;
};

struct StageSample {
    const std::string& node;
    double seconds;
    std::vector<StageAction> actions;
    std::uint64_t activation = 0; // Zero for a silent authoring sample.
    std::size_t depth = 1; // Live frame index, counting the root as one.
};

struct DialoguePage {
    const std::string& node;
    const std::string& speaker;
    const std::string& text;
    const nlohmann::json& values;
    std::vector<const Choice*> options;
    bool waiting = false, ended = false;
};

class IStageAdapter {
public:
    virtual ~IStageAdapter() = default;
    virtual void validate(const StageAction&) const = 0;
    virtual void apply(const StageSample&) = 0;
};

class IPresentationSkin {
public:
    virtual ~IPresentationSkin() = default;
    virtual void show(const DialoguePage&) = 0;
    virtual std::string selected() const { return {}; }
};

void validateStage(const NarrativeProgram&, const IStageAdapter&);
StageSample sampleStage(const NarrativeProgram&, const Cursor&);
DialoguePage dialogue(const NarrativeExecutor&);
void present(const NarrativeExecutor&, IStageAdapter&, IPresentationSkin&);

} // namespace azurerender::narrative

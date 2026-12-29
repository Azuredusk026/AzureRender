#include "NarrativeFlow.hpp"
#include "NarrativeProgram.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace azurerender::narrative {
namespace {
struct Vertex {
    std::vector<Vertex*> predecessors;
    bool stage = false;
    bool reachesPause = false;
    std::size_t prelude = 0;
};
}

std::vector<CommandIssue> inspectAutomaticFlow(const NarrativeProgram& program) {
    std::map<std::string,Vertex> vertices;
    std::vector<Vertex*> ready;
    for (const auto& [id,step] : program.instructions()) {
        auto& vertex = vertices[id];
        if (step.command) {
            const auto mode = program.catalog().at(step.command->type).execution;
            if (mode != Execution::Await) {
                vertex.stage = mode == Execution::Stage;
                for (const auto& route : step.routes)
                    vertices[route.second.node].predecessors.push_back(&vertex);
                continue;
            }
        }
        vertex.reachesPause = true;
        ready.push_back(&vertex);
    }

    // Walk backwards from every dialogue, ending and await. An invoke with
    // multiple outputs needs only one possible escape. Propagate the longest
    // stage prefix across immediate handlers, saturating one above the limit.
    // This also terminates on cycles that can grow an unbounded prefix.
    for (std::size_t i=0; i<ready.size(); ++i) {
        const auto* next = ready[i];
        for (auto* previous : next->predecessors) {
            const auto length = std::min(MaxStagePrelude + 1, next->prelude + (previous->stage ? 1 : 0));
            if (previous->reachesPause && previous->prelude >= length) continue;
            previous->reachesPause = true;
            previous->prelude = length;
            ready.push_back(previous);
        }
    }
    std::vector<CommandIssue> issues;
    for (const auto& [id,vertex] : vertices) {
        if (!vertex.reachesPause)
            issues.push_back({id,"command.routes","No route to dialogue or await from this automatic command"});
        else if (vertex.prelude>MaxStagePrelude)
            issues.push_back({id,"command.routes","Stage commands before dialogue or await exceed " + std::to_string(MaxStagePrelude)});
    }
    return issues;
}

bool followsInvocations(const NarrativeProgram& program, const Destination& from, const Destination& to) {
    if (from.node == to.node && from.input == to.input) return true;
    // Checkpoint validation may follow declared exits, but must never
    // execute the notification or cross another stage or waiting node.
    std::set<const Instruction*> visited;
    std::vector<const Destination*> pending{&from};
    while (!pending.empty()) {
        const auto* next = pending.back();
        pending.pop_back();
        const auto& step = program.instruction(next->node);
        if (!step.command || program.catalog().at(step.command->type).execution != Execution::Invoke ||
            !visited.insert(&step).second) continue;
        for (const auto& [port,target] : step.routes) {
            if (target.node == to.node && target.input == to.input) return true;
            pending.push_back(&target);
        }
    }
    return false;
}
} // namespace azurerender::narrative

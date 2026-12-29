#pragma once

#include "CommandValidation.hpp"
#include <cstddef>

namespace azurerender::narrative {
class NarrativeProgram;
struct Destination;

// Stored in the cursor and in checkpoints for deterministic stage sampling.
inline constexpr std::size_t MaxStagePrelude = 64;

// Run on a structurally valid program. Does not evaluate handlers or test
// runtime conditions. A declared route is a possible route.
std::vector<CommandIssue> inspectAutomaticFlow(const NarrativeProgram&);
bool followsInvocations(const NarrativeProgram&, const Destination& from, const Destination& to);
} // namespace azurerender::narrative

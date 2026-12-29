#pragma once

#include "gameplay/contracts/Blackboard.hpp"

namespace azurerender::narrative {

struct VariableOp {
    enum class Op { Set, Add, Subtract, Equal, Different, Less, AtMost, Greater, AtLeast };
    std::string field;
    Op op;
    nlohmann::json operand;
};
using VariableOps = std::vector<VariableOp>;

VariableOps assignments(const nlohmann::json& row, const gameplay::TypedFields&);
VariableOps conditions(const nlohmann::json& row, const gameplay::TypedFields&);
bool matches(const VariableOps&, const gameplay::Blackboard&);
void applyChanges(const VariableOps&, gameplay::Blackboard&);

} // namespace azurerender::narrative

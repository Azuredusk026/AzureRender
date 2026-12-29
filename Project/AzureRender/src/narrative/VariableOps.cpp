#include "VariableOps.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
using Op = VariableOp::Op;
using FieldKind = gameplay::FieldKind;
using Operators = std::map<std::string,Op>;

VariableOps parse(const Json& row, const char* key, Op literal, const Operators& operations,
                  const gameplay::TypedFields& fields) {
    VariableOps result;
    if (!row.contains(key)) return result;
    const auto& expressions = row.at(key);
    if (!expressions.is_object()) throw std::invalid_argument("Expected field expressions");
    for (const auto& [name,expression] : expressions.items()) {
        const auto& field = fields.at(name);
        if (!expression.is_object()) {
            field.validate(expression);
            result.push_back({name,literal,expression});
            continue;
        }
        const auto found = operations.find(expression.at("op").get<std::string>());
        if (found == operations.end() || expression.size() != 2)
            throw std::invalid_argument("Invalid operation on " + name);
        const auto& operand = expression.at("value");
        const auto kind = found->second;
        if (kind == Op::Equal || kind == Op::Different) field.validate(operand);
        else {
            if (field.kind != FieldKind::Integer && field.kind != FieldKind::Number)
                throw std::invalid_argument("Expected numeric field " + name);
            // Operands can be outside the field range. Check the resulting value on write.
            gameplay::Field numeric;
            numeric.id = field.id;
            numeric.kind = field.kind;
            numeric.validate(operand);
        }
        result.push_back({name,kind,operand});
    }
    return result;
}
} // namespace

VariableOps assignments(const Json& row, const gameplay::TypedFields& fields) {
    static const Operators ops{{"+",Op::Add},{"+=",Op::Add},{"-",Op::Subtract},{"-=",Op::Subtract}};
    return parse(row,"set",Op::Set,ops,fields);
}

VariableOps conditions(const Json& row, const gameplay::TypedFields& fields) {
    static const Operators ops{{"==",Op::Equal},{"!=",Op::Different},{"<",Op::Less},{"<=",Op::AtMost},
                               {">",Op::Greater},{">=",Op::AtLeast}};
    return parse(row,"when",Op::Equal,ops,fields);
}

bool matches(const VariableOps& predicates, const gameplay::Blackboard& state) {
    return std::all_of(predicates.begin(),predicates.end(),[&](const VariableOp& predicate) {
        const Json& x = state.read(predicate.field);
        const Json& y = predicate.operand;
        switch (predicate.op) {
        case Op::Equal: return x == y;
        case Op::Different: return x != y;
        case Op::Less: return x < y;
        case Op::AtMost: return x <= y;
        case Op::Greater: return x > y;
        case Op::AtLeast: return x >= y;
        default: throw std::logic_error("Expected a comparison");
        }
    });
}

void applyChanges(const VariableOps& changes, gameplay::Blackboard& state) {
    if (changes.empty()) return;
    auto patch = Json::object();
    for (const auto& change : changes) {
        const auto& key = change.field;
        if (change.op == Op::Set) {
            patch[key] = change.operand;
            continue;
        }
        if (change.op != Op::Add && change.op != Op::Subtract)
            throw std::logic_error("Expected an assignment");
        const double left = state.read(key).get<double>();
        const double right = change.operand.get<double>();
        const double result = change.op == Op::Add ? left+right : left-right;
        if (!std::isfinite(result) || std::abs(result) > 9007199254740991.)
            throw std::out_of_range("Invalid arithmetic on " + key);
        if (state.schema().at(key).kind == FieldKind::Integer)
            patch[key] = static_cast<std::int64_t>(result);
        else patch[key] = result;
    }
    state.write(patch);
}

} // namespace azurerender::narrative

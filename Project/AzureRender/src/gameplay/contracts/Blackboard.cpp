#include "Blackboard.hpp"

#include <stdexcept>

namespace azurerender::gameplay {

Blackboard::Blackboard(std::shared_ptr<const TypedFields> schema) : schema_(std::move(schema)) {
    if (!schema_) throw std::invalid_argument("A blackboard requires a schema");
    values_ = schema_->defaults();
}

const nlohmann::json& Blackboard::read(const std::string& key) const {
    return values_.at(key);
}

void Blackboard::write(const nlohmann::json& patch) {
    if (!patch.is_object()) throw std::invalid_argument("Expected a blackboard patch");
    if (patch.empty()) return;
    for (const auto& [key,value] : patch.items()) schema_->at(key).validate(value);
    auto next = values_;
    next.update(patch);
    values_.swap(next);
}

void Blackboard::restore(nlohmann::json snapshot) {
    schema_->validate(snapshot);
    values_.swap(snapshot);
}

} // namespace azurerender::gameplay

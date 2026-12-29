#pragma once

#include "TypedFields.hpp"
#include <memory>

namespace azurerender::gameplay {

// A board belongs to one live session. The schema is immutable. A reader
// only holds a reference until the next successful write on the same thread.
class Blackboard final {
public:
    explicit Blackboard(std::shared_ptr<const TypedFields> schema);
    const TypedFields& schema() const noexcept { return *schema_; }
    const nlohmann::json& values() const noexcept { return values_; }
    const nlohmann::json& read(const std::string& key) const;
    void write(const nlohmann::json& patch);
    void restore(nlohmann::json snapshot);
private:
    std::shared_ptr<const TypedFields> schema_;
    nlohmann::json values_;
};

} // namespace azurerender::gameplay

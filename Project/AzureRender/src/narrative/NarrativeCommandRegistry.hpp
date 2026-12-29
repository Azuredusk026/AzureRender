#pragma once

#include "gameplay/contracts/TypedFields.hpp"
#include <cstdint>
#include <map>

namespace azurerender::narrative {

enum class Execution { Invoke, Await, Stage };

struct Port {
    std::string id, label;
};

struct CommandSchema {
    std::string id, title, category, handler;
    std::uint32_t rgb = 0;
    Execution execution{};
    bool timeline = false;
    std::vector<Port> inputs, outputs;
    gameplay::TypedFields parameters, results;

    const Port& input(const std::string& port) const;
    const Port& output(const std::string& port) const;
};

// Built privately for a project, published as a const snapshot. Registration
// accepts data only. Resolving a handler is a separate runtime capability.
class NarrativeCommandRegistry final {
public:
    NarrativeCommandRegistry() = default;
    explicit NarrativeCommandRegistry(const nlohmann::json& manifest);
    void add(const nlohmann::json& descriptor);
    const CommandSchema& at(const std::string& id) const;
    const auto& entries() const noexcept { return entries_; }
    const nlohmann::json& descriptors() const noexcept { return descriptors_; }
private:
    std::map<std::string,CommandSchema> entries_;
    nlohmann::json descriptors_ = nlohmann::json::array();
};

} // namespace azurerender::narrative

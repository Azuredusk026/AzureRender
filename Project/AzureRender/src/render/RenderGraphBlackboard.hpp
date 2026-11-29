#pragma once

#include <any>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace azurerender {

template<class Value>
struct RenderGraphKey {
    std::string_view name;
};

// Each view owns a board for one graph assembly. Values belong to that board.
class RenderGraphBlackboard final {
public:
    RenderGraphBlackboard() = default;
    RenderGraphBlackboard(const RenderGraphBlackboard&) = delete;
    RenderGraphBlackboard& operator=(const RenderGraphBlackboard&) = delete;
    RenderGraphBlackboard(RenderGraphBlackboard&&) = default;
    RenderGraphBlackboard& operator=(RenderGraphBlackboard&&) = default;

    template<class Value>
    void publish(RenderGraphKey<Value> key, Value value) {
        if (key.name.empty()) throw std::invalid_argument("Empty render graph blackboard key");
        if (!values_.try_emplace(std::string(key.name), std::move(value)).second)
            throw std::invalid_argument("Duplicate render graph blackboard key: " + std::string(key.name));
    }

    template<class Value>
    [[nodiscard]] const Value* find(RenderGraphKey<Value> key) const {
        const auto found = values_.find(key.name);
        if (found == values_.end()) return nullptr;
        const auto* value = std::any_cast<Value>(&found->second);
        if (!value) throw std::logic_error("Render graph blackboard type mismatch: " + found->first);
        return value;
    }

    template<class Value>
    [[nodiscard]] const Value& require(RenderGraphKey<Value> key) const {
        if (const auto* value = find(key)) return *value;
        throw std::logic_error("Missing render graph input: " + std::string(key.name));
    }

private:
    std::map<std::string, std::any, std::less<>> values_;
};

} // namespace azurerender

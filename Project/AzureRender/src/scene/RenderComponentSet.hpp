#pragma once

#include <any>
#include <map>
#include <string>
#include <nlohmann/json.hpp>

namespace azurerender::scene {
// Immutable once published. A view can retain this snapshot while the editor edits its document.
struct RenderComponentSet {
    template<class T> const T* get() const {
        const auto found = values.find(T::kTypeId);
        return found == values.end() ? nullptr : std::any_cast<T>(&found->second);
    }
    std::map<std::string, std::any> values;
    nlohmann::json envelopes = nlohmann::json::object();
};
} // namespace azurerender::scene

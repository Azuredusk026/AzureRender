#pragma once

#include <any>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace azurerender {

// A value snapshot indexed by the same stable type names used in scene data.
// Blending builds it privately. Render features only receive a const snapshot.
class FeatureSettingsBag final {
public:
    template<class T>
    [[nodiscard]] const T* find(std::string_view typeId) const {
        const auto it = entries_.find(typeId);
        if (it == entries_.end()) return nullptr;
        const auto* value = std::any_cast<T>(&it->second);
        if (!value) throw std::logic_error("Volume settings type mismatch: " + it->first);
        return value;
    }

    template<class T>
    [[nodiscard]] const T* find() const { return find<T>(T::kVolumeId); }

    template<class T>
    T& getOrAdd(const std::string& typeId, const T& initial) {
        if (typeId.empty()) throw std::invalid_argument("Empty volume settings type id");
        auto& entry = entries_.try_emplace(typeId, initial).first->second;
        auto* value = std::any_cast<T>(&entry);
        if (!value) throw std::logic_error("Volume settings type mismatch: " + typeId);
        return *value;
    }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

private:
    std::map<std::string, std::any, std::less<>> entries_;
};
} // namespace azurerender

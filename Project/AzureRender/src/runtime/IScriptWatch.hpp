#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>

namespace azurerender {

// A backend can offer explicitly published fields without giving the host
// a VM handle, an expression evaluator or write access to live objects.
using ScriptWatchValue = std::variant<bool, std::int64_t, double, std::string>;

struct ScriptWatchKey {
    std::string node;
    std::string asset;
    std::string group;
    std::string name;

    bool operator<(const ScriptWatchKey& rhs) const noexcept {
        return std::tie(node, asset, group, name) < std::tie(rhs.node, rhs.asset, rhs.group, rhs.name);
    }
};

struct ScriptWatchFrame {
    std::map<ScriptWatchKey, ScriptWatchValue> fields;
    std::size_t skipped = 0;
    bool truncated = false;
    bool enabled = false;
};

class IScriptWatch {
public:
    virtual ~IScriptWatch() = default;
    // Enable on the owner thread before the first script runs. A capture
    // returns native values owned by the caller and never invokes game code.
    virtual void enableWatch() = 0;
    virtual ScriptWatchFrame captureWatch() const = 0;

    // The reference belongs to this instance only. Never persist a baseline
    // in the scene, undo stack, script environment or user save data.
    void clearWatchReference() noexcept { reference_.reset(); }
    const std::optional<ScriptWatchFrame>& watchReference() const noexcept { return reference_; }
    bool pinWatchReference() {
        auto value = captureWatch();
        if (!value.enabled || value.truncated || value.fields.empty()) return false;
        reference_ = std::move(value);
        return true;
    }

private:
    std::optional<ScriptWatchFrame> reference_;
};

} // namespace azurerender

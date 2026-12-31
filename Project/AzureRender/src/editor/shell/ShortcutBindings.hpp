#pragma once

#include "foundation/SettingRegistry.hpp"
#include "editor/commands/EditService.hpp"
#include <string_view>

namespace azurerender::studio {

inline bool shortcut(std::string_view key) { return key.rfind("editor.shortcuts.", 0) == 0; }

// Check the resolved binding, including values queued earlier in the frame.
// User preferences also have to remain unique after session overrides go away.
inline std::string shortcutConflict(const nlohmann::json& fields, const std::string& key,
                                    const std::string& source, const nlohmann::json* binding = nullptr) {
    if (!shortcut(key) || !fields.contains(key)) return {};
    const auto projected = [&](const std::string& name, const nlohmann::json& field, bool persisted) {
        const auto& layers = field.at("layers");
        const auto& pendingSource = field.at("pendingSource");
        if (name != key && !persisted) return field.at("pending");
        for (const auto* layer : {"console", "command-line", "project", "user-file", "default-file", "default"}) {
            const std::string_view id(layer);
            if (persisted && id != "user-file" && id != "default-file" && id != "default") continue;
            if (name == key && source == layer) {
                if (binding) return *binding;
                continue;
            }
            if (pendingSource == layer) return field.at("pending");
            if (id == "user-file" && field.at("source") == layer &&
                (pendingSource == "default" || pendingSource == "default-file")) continue;
            if (layers.contains(layer)) return layers.at(layer);
        }
        return field.at("default");
    };
    for (bool preferences : {false, true}) {
        if (preferences && source != "user-file") continue;
        const auto candidate = projected(key, fields.at(key), preferences);
        for (const auto& [other, field] : fields.items())
            if (other != key && shortcut(other) && projected(other, field, preferences) == candidate)
                return other;
    }
    return {};
}

template<class Apply>
EditResult withShortcutCheck(const SettingRegistry& settings, const EditService& edits,
                             const std::string& command, const nlohmann::json& args, Apply apply) {
    if ((command != "settings.reset" && command != "settings.set") ||
        !args.contains("name") || !args["name"].is_string() ||
        (args.contains("source") && !args["source"].is_string())) return apply();
    const auto& key = args.at("name").get_ref<const std::string&>();
    if (!shortcut(key)) return apply();
    const auto source = args.value("source", std::string("console"));
    if (source != "console" && source != "user-file") return apply();
    if (command == "settings.set" && (!args.contains("value") || !args["value"].is_string())) return apply();
    const auto* binding = command == "settings.set" ? &args.at("value") : nullptr;
    const auto conflict = shortcutConflict(*settings.descriptionSnapshot(), key, source, binding);
    if (conflict.empty()) return apply();
    EditResult rejected;
    rejected.version = edits.version();
    rejected.diagnostics.push_back({{"code", "RejectedOperation"}, {"message", "Scene shortcut is already assigned"},
                                    {"conflict", conflict}});
    return rejected;
}

} // namespace azurerender::studio

#include "AssetEditorRegistry.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include <filesystem>
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
void lowercase(std::string& text) {
    for (auto& ch : text) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
}
}

void AssetEditorRegistry::add(AssetEditorDescriptor descriptor) {
    const auto& type = descriptor.type;
    if (type.empty() || descriptor.label.empty() || descriptor.openOperation.empty())
        throw std::invalid_argument("Asset editor requires type, label and operation");
    if (entries_.count(type)) throw std::invalid_argument("Duplicate asset editor: " + type);
    if (descriptor.createMenuLabel.empty() != descriptor.createOperation.empty() ||
        (!descriptor.createOperation.empty() && descriptor.extensions.empty()))
        throw std::invalid_argument("Asset creation requires label, operation and extension: " + type);
    if (descriptor.componentType.empty() && !descriptor.openButtonLabel.empty())
        throw std::invalid_argument("Editor button requires a component type: " + type);
    if (forComponent(descriptor.componentType))
        throw std::invalid_argument("Duplicate component editor: " + descriptor.componentType);

    std::set<std::string> unique;
    for (auto& extension : descriptor.extensions) {
        lowercase(extension);
        if (extension.size() < 2 || extension.front() != '.' || extension.back() == '.' ||
            extension.find("..") != std::string::npos ||
            extension.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-_") != std::string::npos)
            throw std::invalid_argument("Invalid asset editor extension: " + extension);
        if (!unique.insert(extension).second || extensions_.count(extension))
            throw std::invalid_argument("Duplicate asset editor extension: " + extension);
    }
    for (const auto& extension : descriptor.extensions) extensions_.emplace(extension, type);
    const auto id = type;
    entries_.emplace(id, std::move(descriptor));
}

const AssetEditorDescriptor* AssetEditorRegistry::forComponent(const std::string& componentType) const {
    if (componentType.empty()) return nullptr;
    for (const auto& [type, editor] : entries_)
        if (editor.componentType == componentType) return &editor;
    return nullptr;
}

const AssetEditorDescriptor* AssetEditorRegistry::find(const std::string& type, const std::string& source) const {
    const auto exact = entries_.find(type);
    // 专用编辑器优先。通用检查器允许更精确的复合扩展名，例如 .motion.json。
    if (exact != entries_.end() && exact->second.openOperation != "asset.inspect") return &exact->second;
    if (!source.empty()) {
        auto name = source.substr(source.find_last_of("/\\") + 1);
        lowercase(name);
        for (auto dot = name.find('.'); dot != std::string::npos; dot = name.find('.', dot + 1)) {
            const auto match = extensions_.find(name.substr(dot));
            if (match != extensions_.end()) return &entries_.at(match->second);
        }
        if (exact == entries_.end()) {
            const auto* runtime = assetTypeRegistry().classify(std::filesystem::u8path(name));
            if (runtime) {
                const auto fallback = entries_.find(runtime->id);
                if (fallback != entries_.end()) return &fallback->second;
            }
        }
    }
    return exact == entries_.end() ? nullptr : &exact->second;
}

nlohmann::json AssetEditorRegistry::open(const std::string& type, const std::string& asset,
                                         const std::string& source) const {
    const auto* editor = find(type, source.empty() ? asset : source);
    if (!editor) throw std::invalid_argument("No editor registered for asset type: " + type);
    nlohmann::json result = {{"asset",asset}, {"type",editor->type}, {"label",editor->label},
                             {"operation",editor->openOperation}};
    if (!editor->panelId.empty()) result["panelId"] = editor->panelId;
    return result;
}

AssetEditorRegistry AssetEditorRegistry::builtins() {
    AssetEditorRegistry result;
    for (const auto& [id, type] : assetTypeRegistry().types()) {
        if (id == "level") result.add({id, type.label, "document.open", "Scene", "level.create", {".azurelevel"}});
        else if (id == "prefab") result.add({id, type.label, "asset.inspect", "Prefab", "prefab.create-empty", {".azureprefab"}});
        else if (id == "material") result.add({id, type.label, "material.describe", "Material", "material.create", {".azurematerial"}});
        else result.add({id, type.label, id == "image" ? "texture.describe" : id == "model" ? "preview.asset" : "asset.inspect"});
    }
    return result;
}
}

#pragma once

#include "extensions/ExtensionFactories.hpp"
#include "extensions/IEditorPanel.hpp"
#include "extensions/IEditorPlugin.hpp"
#include <map>

namespace azurerender {
struct EditorPackageInfo {
    std::string id, chinese, english, summary, version;
};

inline std::string editorPackageId(std::string id) {
    if (id=="unity_import" || id=="animator_graph" || id=="audio_mixer")
        id[id.find('_')]='-';
    return id;
}

// Canonicalize before duplicate and dependency checks, including providers
// built against the three original registration names.
class EditorPluginRegistry {
    using Registry = ExtensionRegistry<IEditorPlugin>;
    Registry registry_;
    std::map<std::string, EditorPackageInfo> info_;
public:
    using Factory = Registry::Factory;
    static constexpr auto kApiVersion = Registry::kApiVersion;
    void registerFactory(ExtensionDescriptor descriptor, Factory factory) {
        auto& id = descriptor.id;
        id = editorPackageId(id);
        if (id.empty() || id.size()>128 || id.front()=='-' || id.back()=='-' ||
            id.find("--")!=std::string::npos ||
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=std::string::npos)
            throw std::invalid_argument("Expected a kebab-case editor plugin ID: "+id);
        for (auto& dep : descriptor.dependencies) dep=editorPackageId(dep);
        registry_.registerFactory(std::move(descriptor),std::move(factory));
    }
    void describe(EditorPackageInfo package) {
        const auto key = package.id;
        if (!registry_.contains(key) || package.chinese.empty() || package.english.empty() ||
            package.summary.empty() || package.version.empty() || !info_.emplace(key,std::move(package)).second)
            throw std::invalid_argument("Unknown, incomplete or duplicate package: "+key);
    }
    EditorPackageInfo info(const std::string& id) const {
        const auto found=info_.find(id);
        return found==info_.end() ? EditorPackageInfo{id,id,id,"项目扩展","1.0.0"} : found->second;
    }
    bool hasPackageManager() const noexcept { return !info_.empty(); }
    auto descriptors() const { return registry_.descriptors(); }
    bool contains(const std::string& id) const { return registry_.contains(editorPackageId(id)); }
    auto create(const std::string& id) const { return registry_.create(editorPackageId(id)); }
    auto createAll() const { return registry_.createAll(); }
};
using EditorPanelRegistry = ExtensionRegistry<IEditorPanel>;
} // namespace azurerender

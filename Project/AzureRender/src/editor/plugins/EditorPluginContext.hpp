#pragma once

#include "editor/commands/EditRegistry.hpp"
#include "editor/content/AssetEditorRegistry.hpp"
#include "editor/plugins/DocumentServices.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "editor/plugins/EditorPreview.hpp"
#include "editor/viewport/ViewportOverlayRegistry.hpp"
#include "extensions/EditorExtensions.hpp"

namespace azurerender {
class EditorSession;
class EditorContext;
class GameUiPreview;

// Each contribution has one owner. Keys are checked at installation, before
// the new project may replace the current one.
template<class Signature>
class EditorProviders {
public:
    using Provider = std::function<Signature>;
    void add(std::string id, Provider provider) {
        if (id.empty() || !provider || !entries_.emplace(std::move(id), std::move(provider)).second)
            throw std::invalid_argument("Missing or duplicate editor provider");
    }
    const Provider& at(const std::string& id) const {
        auto it = entries_.find(id);
        if (it == entries_.end()) throw std::invalid_argument("Unknown editor provider: " + id);
        return it->second;
    }
    const auto& entries() const { return entries_; }
private:
    std::map<std::string, Provider> entries_;
};

using EditorDiagnostics = EditorProviders<nlohmann::json(EditorContext&)>;

// Borrowed implementations belong to the provider plugin, which remains
// mounted until all its dependants have shut down.
class EditorServices {
public:
    template<class T> void provide(T& service) {
        if constexpr (std::is_same_v<T,ISceneViewSource>) modes.add(package_,service);
        else if (!entries_.emplace(typeid(T), &service).second)
            throw std::invalid_argument("Duplicate editor service");
    }
    template<class T> T* find() const {
        if constexpr (std::is_same_v<T,ISceneViewSource>) return modes.selected();
        const auto found = entries_.find(typeid(T));
        return found == entries_.end() ? nullptr : static_cast<T*>(found->second);
    }
    ScenePreviewModes modes;
private:
    friend class EditorPlugins;
    std::string package_;
    std::map<std::type_index, void*> entries_;
};

struct EditorViewContributions {
    using Observe = std::function<void(const std::string&)>;
    EditorProviders<void(const Observe&)> renderInspector;
    EditorProviders<void(const EditorPanelUi&)> workbench;
    EditorProviders<void()> endFrame;
    EditorProviders<nlohmann::json()> observations;
    EditorProviders<GameUiPreview*()> previews;
};

// The session is for deferred command and view callbacks only. The target
// document and config describe the candidate even during a project switch.
struct EditorPluginContext {
    EditorSession& session;
    const EditorContext& target;
    const nlohmann::json& config;
    EditorPanelRegistry& panels;
    EditRegistry& commands;
    ViewportOverlayRegistry& overlays;
    AssetEditorRegistry& assets;
    DocumentServiceRegistry& documents;
    EditorDiagnostics& diagnostics;
    EditorViewContributions& views;
    EditorServices& services;

    // 安装时按 IEditorPanel::id() 指定 Window 分类。分类只对本插件面板生效。
    // 可选 General、Rendering、Animation、Audio、UI Toolkit、Narrative、Effects、Analysis。
    void setWindowCategory(std::string panelId, std::string category);
    std::map<std::string, std::string> windowCategories;

    // Registered documents are created with their tab, on first use only.
    template<class T, class Factory>
    void registerDirtyDocument(Factory create) {
        static_assert(std::is_base_of_v<IDirtyDocument,T>, "Implement IDirtyDocument");
        documents.add<T>(std::move(create));
    }
};
} // namespace azurerender

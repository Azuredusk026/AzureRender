#pragma once

#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/commands/EditService.hpp"
#include <vector>

namespace azurerender {
class EditorWorkspace;

struct PackagePanelState {
    std::string search;
    bool enabledOnly=false;
};

// One complete, project-scoped registration set. All writes happen during
// prepare(). A document gets a fresh command registry and lazy local services.
class EditorPlugins final {
public:
    static std::unique_ptr<EditorPlugins> prepare(
        const EditorPluginRegistry&, EditorSession&, const EditorContext&);
    ~EditorPlugins();
    EditorPlugins(const EditorPlugins&) = delete;
    EditorPlugins& operator=(const EditorPlugins&) = delete;

    EditorWorkspace workspace(const EditorWorkspace&, const EditorPlugins* previous) const;
    std::unique_ptr<EditService> edits(EditorSession&, const std::shared_ptr<EditorContext>&, EditService::Enabled) const;
    // toolGroups 按套件标识列出面板。windowGroups 按 Window 菜单分类列出同一批面板。
    const auto& toolGroups() const noexcept { return toolGroups_; }
    const auto& windowGroups() const noexcept { return windowGroups_; }
    const auto& panels() const { return panels_; }
    const auto& documents() const { return documents_; }
    const auto& views() const { return views_; }
    ViewportOverlayRegistry& overlays() { return overlays_; }
    AssetEditorRegistry& assets() { return assets_; }
    template<class T> T* service() const { return services_.find<T>(); }
    ScenePreviewModes& previewModes() noexcept { return services_.modes; }
    const ScenePreviewModes& previewModes() const noexcept { return services_.modes; }
    GameUiPreview* preview() const;
    void observe(nlohmann::json& report) const;
    bool pending() const noexcept { return bool(pending_); }
    const auto& packageReport() const noexcept { return report_; }
    const auto& packageError() const noexcept { return packageError_; }

private:
    friend class EditorSession;
    explicit EditorPlugins(EditorSession&);
    static nlohmann::json readManifest(const EditorContext&);
    void registerPackages(const EditorPluginRegistry&,EditorSession&,const EditorContext&);
    void queuePackage(const EditorPluginRegistry&,EditorSession&,std::string,bool);
    nlohmann::json manifest_, report_;
    std::string packageError_;
    PackagePanelState packagePanel_;
    std::unique_ptr<EditorPlugins> pending_;
    void install(const EditorPluginRegistry&, EditorSession&, const EditorContext&);
    std::vector<std::unique_ptr<IEditorPlugin>> instances_;
    std::vector<std::string> active_;
    std::map<std::string,std::vector<std::string>> toolGroups_;
    std::map<std::string,std::vector<std::string>> windowGroups_;
    std::shared_ptr<void> lifetime_ = std::make_shared<int>(0);
    EditRegistry commands_;
    ViewportOverlayRegistry overlays_ = ViewportOverlayRegistry::builtins();
    AssetEditorRegistry assets_ = AssetEditorRegistry::builtins();
    DocumentServiceRegistry documents_;
    EditorDiagnostics diagnostics_;
    EditorViewContributions views_;
    EditorServices services_;
    std::vector<std::unique_ptr<IEditorPanel>> panels_;
};
} // namespace azurerender

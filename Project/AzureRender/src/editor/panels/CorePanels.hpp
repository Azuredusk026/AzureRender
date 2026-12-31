#pragma once
#include "editor/IEditorPanel.hpp"
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include <imgui.h>
#include <vulkan/vulkan.h>
#include <functional>
#include <optional>
#include <set>
namespace azurerender {
class HierarchyClipboard;
class EditorNotifications;
// Borrowed host capabilities; panel objects own their presentation state.
struct CorePanelServices {
    EditorSession& session;
    EditorWorkspace& workspace;
    float& dpi;
    nlohmann::json& widgets;
    std::function<void(const std::string&)> observe;
    std::function<void(const std::string&)> copyId;
    std::function<void(const std::string&)> transferError;
    HierarchyClipboard& clipboard;
    EditorNotifications& notifications;
    std::function<void(nlohmann::json)> exportSelection;
    std::function<void(const SceneNode&)> materialSlots,physics;
    std::function<void()> textureDialog;
    std::function<void(const std::string&)> openMaterial;
    std::function<VkDescriptorSet(std::uint64_t)> previewTexture;
    std::function<void(const char*,std::string&,const std::string&,bool,const std::vector<std::string>&)> pathInput;
};
struct OutlinerPanelState {
    struct SearchLocation { std::string document, text; };
    struct Rename {
        std::string document, node, value;
        bool focus = true;
        ImVec2 min, max;
    };
    ImGuiTextFilter outlinerFilter_;
    std::optional<SearchLocation> beforeReveal_;
    std::optional<Rename> rename_;
    std::set<std::string> openNodeIds_;
};
struct InspectorPanelState {
    ImGuiTextFilter referenceFilter_,componentFilter_,propertyFilter_;
    bool focusComponentSearch_=false;
    bool focusReferenceSearch_=false;
    std::string metadataDocument_, levelSchema_;
};
struct AssetPanelState {
    struct BrowseLocation {
        std::string mount, directory, type, search;
        std::set<std::string> selection;
        float scroll = 0;
    };
    ImGuiTextFilter assetFilter_;
    std::optional<BrowseLocation> beforeReveal_;
    std::optional<float> restoreScroll_;
    std::string browseProject_, pendingReveal_;
    float assetScroll_ = 0;
    nlohmann::json contentView_=nlohmann::json::object();
    bool assetGrid_ = false;
    bool closeImportPopup_ = false;
    std::string assetDirectory_;
    std::string selectedFolder_;
    std::string assetMount_;
    std::string assetNavigationDiagnostic_;
    std::vector<std::pair<std::string,std::string>> assetNavigation_={{"",""}};
    std::size_t assetNavigationIndex_=0;
    std::uint64_t assetPreviewHandle_=0;
    std::string assetPreviewTitle_;
    bool assetPreviewRequested_=false;
    std::string primitiveKind_="cube",primitiveName_="Primitive.glb";
    std::string materialName_="Material.azurematerial",materialAsset_;
    bool materialDialogRequested_=false;
    nlohmann::json materialSnapshot_;
    std::string materialDraftAsset_,materialSurfaceDraft_,materialDraftError_;
    nlohmann::json materialImagesDraft_;
    std::array<float,3> primitiveSize_{1,1,1};
    int primitiveSegments_=12;
    std::set<std::string> selectedAssets_,textureFields_;
    nlohmann::json exportRequest_=nlohmann::json::object(),exportImpact_;
    std::string exportFormat_,exportDestination_,exportTask_;
    bool exportDialogRequested_=false,exportReplace_=false;
    nlohmann::json textureSnapshot_,contentImpact_,contentRequest_,dependencySnapshot_;
    std::string contentValue_, contentFolder_, contentExtension_, contentOperation_;
    bool contentDialogRequested_=false,textureDialogRequested_=false,dependencyDialogRequested_=false;
    std::string assetTypeId_,importPath_;
    nlohmann::json visibleAssets_=nlohmann::json::array();
};
class OutlinerPanel final : public IEditorPanel {
public:
    explicit OutlinerPanel(CorePanelServices services):services_(std::move(services)){}
    std::string_view id() const noexcept override { return "outliner"; }
    std::string_view title() const noexcept override { return "场景层级"; }
    void requestRename();
    void commitBlurredRename();
    void draw(PanelContext&) override;
    OutlinerPanelState presentation;
private:
    void commitRename();
    CorePanelServices services_;
};
class InspectorPanel final : public IEditorPanel {
public:
    explicit InspectorPanel(CorePanelServices services):services_(std::move(services)){}
    std::string_view id() const noexcept override { return "inspector"; }
    std::string_view title() const noexcept override { return "属性"; }
    void draw(PanelContext&) override;
    InspectorPanelState presentation;
private: CorePanelServices services_;
};
class AssetBrowserPanel final : public IEditorPanel {
public:
    explicit AssetBrowserPanel(CorePanelServices services):services_(std::move(services)){}
    std::string_view id() const noexcept override { return "assets"; }
    std::string_view title() const noexcept override { return "资源"; }
    void draw(PanelContext&) override;
    void drawAssetMenu(const std::function<void(const std::string&)>& focus);
    AssetPanelState presentation;
private: CorePanelServices services_;
};
}

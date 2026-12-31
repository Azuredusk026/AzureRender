#pragma once
#include "editor/EditorContext.hpp"
#include "editor/commands/EditService.hpp"
#include "editor/SelectionService.hpp"
#include "editor/viewport/GizmoController.hpp"
#include "editor/viewport/EditorViewDescriptor.hpp"
#include "editor/animation/AnimationPreviewService.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "editor/plugins/DocumentServices.hpp"
#include <map>
namespace azurerender {
class RenderTelemetry;
class EditorDocumentManager {
public:
    struct Document {
        std::shared_ptr<EditorContext> context;
        std::shared_ptr<EditService> edits;
        std::shared_ptr<SelectionService> selection;
        std::shared_ptr<GizmoController> gizmo;
        EditorViewDescriptor view;
        AnimationPreviewService animations;
        WorkbenchPresetService workbench;
        std::shared_ptr<RenderTelemetry> telemetry;
        DocumentServices services;
        bool dirty() const { return context->dirty() || services.dirty(); }
    };
    std::string add(Document document);
    Document& at(const std::string& id);
    const Document& at(const std::string& id) const;
    std::string find(const std::filesystem::path& path) const;
    nlohmann::json describe(const std::string& active,bool versions=true) const;
    void save(const std::string& id);
    void erase(const std::string& id);
    void clear(){documents_.clear();}
    bool dirtyExcept(const std::string& id = {}) const;
    bool dirtyPlugins() const;
    nlohmann::json dirtyReport() const;
    void saveAll();
    std::size_t size() const{return documents_.size();}
private:
    std::map<std::string,Document> documents_;
};
}

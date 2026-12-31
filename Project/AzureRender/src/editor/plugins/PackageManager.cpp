#include "editor/plugins/EditorPlugins.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "foundation/FileLock.hpp"
#include "foundation/PublishText.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>

namespace azurerender {
using Json = nlohmann::json;
std::unique_ptr<IEditorPanel> makePackagePanel(EditorSession&,PackagePanelState&);

Json EditorPlugins::readManifest(const EditorContext& target) {
    if (!target.isProject()) return Json::object();
    std::ifstream file(target.project().file, std::ios::binary);
    if (!file) throw EditRejection("无法读取当前工程清单。");
    auto result = Json::parse(file);
    if (!result.is_object()) throw EditRejection("工程清单必须是 JSON 对象。");
    return result;
}

void EditorPlugins::registerPackages(const EditorPluginRegistry& catalog, EditorSession& session,
                                     const EditorContext& target) {
    using editor_commands::schema;
    report_["active"] = active_;
    auto& rows = report_["packages"] = Json::array();
    for (const auto& descriptor : catalog.descriptors()) {
        const auto info = catalog.info(descriptor.id);
        rows.push_back({{"id",info.id},{"chinese",info.chinese},{"english",info.english},
            {"summary",info.summary},{"version",info.version},{"dependencies",descriptor.dependencies},
            {"enabled",std::find(active_.begin(),active_.end(),info.id)!=active_.end()}});
    }
    if (!target.isProject()) return;
    commands_.add({"package.list",1,schema()},[this](EditorContext&,const Json&) {
        auto report = report_;
        report["pending"] = pending();
        report["error"] = packageError_;
        return report;
    });
    commands_.add({"package.set",1,schema({{"id",{{"type","string"},{"maxLength",128}}},
            {"enabled",{{"type","boolean"}}}},{"id","enabled"}),false,false,true},
        [this,&catalog,&session](EditorContext&,const Json& args) {
            packageError_.clear();
            try {
                queuePackage(catalog,session,editorPackageId(args.at("id")),args.at("enabled"));
            } catch (const std::exception& ex) {
                packageError_=ex.what();
                throw EditRejection(packageError_);
            }
            return Json{{"pending",pending()}};
        });
    if (catalog.hasPackageManager()) panels_.push_back(makePackagePanel(session,packagePanel_));
}

void EditorPlugins::queuePackage(const EditorPluginRegistry& catalog,EditorSession& session,
                                 std::string id,bool enabled) {
    if (pending()) throw EditRejection("请等待当前包操作完成。");
    if (!catalog.contains(id)) throw EditRejection("当前编辑器未安装该包："+id);
    if (session.documents().dirtyPlugins())
        throw EditRejection("有未保存的插件文档。请按 Ctrl+Shift+S 全部保存后再更改包。");
    if (session.documentGuard().state()!=DocumentActionState::Idle)
        throw EditRejection("请先处理未保存的修改。");
    if (readManifest(session.context()) != manifest_)
        throw EditRejection("工程清单已在外部修改，请重新打开工程。");
    if (enabled == (std::find(active_.begin(),active_.end(),id)!=active_.end())) return;
    auto next = manifest_;
    auto& entries = next["plugins"];
    if (entries.is_null()) entries=Json::array();
    bool found=false;
    for (auto& row : entries) {
        const bool simple=row.is_string();
        const auto key=editorPackageId((simple ? row : row.at("id")).get<std::string>());
        if (simple) row=key;
        else row["id"]=key;
        if (key!=id) continue;
        found=true;
        if (simple) row=Json{{"id",key}};
        row["enabled"]=enabled;
    }
    if (!found) entries.push_back(id);
    auto candidate=std::unique_ptr<EditorPlugins>(new EditorPlugins(session));
    candidate->manifest_=std::move(next);
    candidate->packagePanel_=packagePanel_;
    candidate->install(catalog,session,session.context());
    // Check collisions with built-in panels while the initiating command can
    // still report the error. Draw callbacks may not destroy their own panel.
    candidate->workspace(session.workspace(),this);
    pending_=std::move(candidate);
}

void EditorSession::applyPackageChanges() {
    auto candidate=std::move(plugins_->pending_);
    try {
        if (playing() || building() || creatingProject_ || pendingProject_ || context_->importing() ||
            reimporting_ || dropImporting() || gizmo_->active() || !pendingDocument_.empty() ||
            !closingDocument_.empty() || documentGuard_->state()!=DocumentActionState::Idle ||
            (proposals_ && proposals_->state()==ProposalState::Generating))
            throw EditRejection("请在当前编辑任务结束后重试。");

        if (documents_.dirtyPlugins())
            throw EditRejection("插件文档已修改。请按 Ctrl+Shift+S 全部保存后重试。");
        const auto& mode=plugins_->previewModes().active();
        if (candidate->previewModes().sources().count(mode)) candidate->previewModes().select(mode);
        auto workspace=candidate->workspace(workspace_,plugins_.get());
        for (const auto& panel : candidate->panels()) {
            const std::string key(panel->id());
            workspace.setVisible(key, !workspace_.offered(key) || workspace_.visible(key));
        }
        // Build replacement bindings for every tab. Scene objects, authored
        // undo, viewport cameras and unsaved scene edits stay in their tabs.
        struct Binding {
            EditorDocumentManager::Document* tab;
            std::shared_ptr<EditService> edits;
            std::shared_ptr<SelectionService> selection;
        };
        std::vector<Binding> bindings;
        std::unique_ptr<ProposalController> proposals;
        auto& active=documents_.at(context_->documentId());
        for (const auto& row : documents_.describe(context_->documentId(),false)) {
            auto& tab=documents_.at(row.at("id"));
            std::shared_ptr<EditService> edits=candidate->edits(*this,tab.context,
                [this](const EditDescriptor& descriptor){return editEnabled(descriptor);});
            auto selection=std::make_shared<SelectionService>(*tab.context,*edits);
            if (&tab==&active && model_)
                proposals=std::make_unique<ProposalController>(*context_,*edits,generators_,*model_);
            bindings.push_back({&tab,std::move(edits),std::move(selection)});
        }
        const auto file=context_->project().file;
        const auto lockDirectory=file.parent_path()/".azure"/"locks";
        std::filesystem::create_directories(lockDirectory);
        const FileLock lock(lockDirectory/"packages.lock",std::chrono::milliseconds(150));
        if (EditorPlugins::readManifest(*context_)!=plugins_->manifest_)
            throw EditRejection("工程清单已在外部修改，请重新打开工程。");
        publishText(file,candidate->manifest_.dump(2)+"\n");

        proposals_.reset();
        for (auto& binding : bindings) {
            auto& tab=*binding.tab;
            tab.edits->retireSessionHistory();
            tab.services={};
            tab.selection=std::move(binding.selection);
            tab.edits=std::move(binding.edits);
        }
        selection_=active.selection;
        edits_=active.edits;
        proposals_=std::move(proposals);
        workspace_=std::move(workspace);
        plugins_=std::move(candidate);
        workspaceChanged_=true;
        references_.cancel();
        for (const auto& doc : projectView().preloadDocuments()) {
            if (!documents_.find(doc.path).empty()) continue;
            try { attachDocument(context_->openRelatedLevel(doc.file)); }
            catch (const std::exception& ex) { recordError("document.preload",ex.what()); }
        }
    } catch (const std::exception& ex) {
        plugins_->packageError_=ex.what();
        recordError("package.set",ex.what());
    }
}
} // namespace azurerender

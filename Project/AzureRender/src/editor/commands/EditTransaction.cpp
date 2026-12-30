#include "editor/commands/EditTransaction.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/ComponentCodec.hpp"
#include "scene/RenderResourceReferences.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
namespace azurerender {
std::string newDocumentIdentity() {
    static std::atomic<std::uint64_t> sequence{0};
    return std::to_string(std::chrono::system_clock::now().time_since_epoch().count())+"-"+std::to_string(++sequence);
}
std::string documentFingerprint(const nlohmann::json& content) {
    std::uint64_t hash=14695981039346656037ULL;
    for(const auto value:content.dump()) { hash^=static_cast<unsigned char>(value);hash*=1099511628211ULL; }
    std::ostringstream text;text<<"fnv1a64:"<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return text.str();
}
nlohmann::json EditorContext::documentContent() const {
    auto nodes=nlohmann::json::array(),resources=nlohmann::json::array(),lights=nlohmann::json::array();
    for(const auto& node:scene_.nodes)nodes.push_back({{"id",node.id},{"name",node.name},{"parentId",node.parentId},
        {"resourceId",node.resourceId},{"visible",node.visible},{"translation",node.translation},{"rotation",node.rotation},
        {"scale",node.scale},{"prefabSource",node.prefabSource},{"instanceOf",node.instanceOf},{"materialSlots",node.materialSlots}});
    for(const auto& resource:scene_.resources)resources.push_back({{"id",resource.id},{"type",resource.type},{"path",resource.path.generic_u8string()}});
    for(const auto& light:scene_.lights)lights.push_back({{"id",light.id},{"nodeId",light.nodeId},{"color",light.color},
        {"intensity",light.intensity},{"radius",light.radius},{"enabled",light.enabled},{"shape",light.shape}});
    const auto& settings=renderSettings();auto render=encodeLevelRenderSettings(settings);
    render["schemaVersion"]=RenderSettings::kSchemaVersion;
    render["sceneType"]=static_cast<unsigned>(settings.sceneType);
    render["renderPath"]=static_cast<unsigned>(settings.renderPath);
    render["styleMaskStrength"]=settings.styleMaskStrength;render["diffuseBandThreshold"]=settings.diffuseBandThreshold;
    render["diagnosticView"]=settings.diagnosticView;render["morphWeights"]=settings.morphWeights;
    render["faceMirror"]=settings.faceSdf.mirrorHorizontal;render["noseShadow"]=settings.faceSdf.noseShadowStrength;
    render["jawShadow"]=settings.faceSdf.jawShadowStrength;render["faceShadowColor"]=settings.faceSdf.shadowColor;
    for (const auto& option : builtinSceneSettings().options())
        render[option.field] = option.read(settings.sceneSettings);
    auto references=nlohmann::json::object();
    for(const auto& reference:resourceReferences_)references[reference.first.generic_u8string()]=reference.second;
    auto source=sourceLevel_.is_object()?sourceLevel_:nlohmann::json::object();
    for(const auto* field:{"nodes","resources","lights","renderSettings"})source.erase(field);
    if(source.contains("prefabs"))for(auto& instance:source["prefabs"])instance.erase("overrides");
    return {{"id",scene_.sceneId},{"nodes",nodes},{"resources",resources},{"lights",lights},
        {"components",runtimeComponents()},{"sourceLevel",source},{"renderSettings",render},{"resourceReferences",references}};
}
void EditorContext::checkpointSaved(){savedFingerprint_=documentFingerprint(documentContent());dirty_=false;}
void EditorContext::refreshDirty(){dirty_=documentFingerprint(documentContent())!=savedFingerprint_;}
DocumentVersion EditorContext::documentVersion() const { return {documentId_,revision_,documentFingerprint(documentContent())}; }
// A drag can submit a candidate on every frame. Restore the current document
// once, without publishing a scene-open event or rescanning its asset files.
EditorContext::EditorContext(TransactionCopy, const EditorContext& source)
    : scenePath_(source.scenePath_), savedFingerprint_(source.savedFingerprint_),
      importSummary_(source.importSummary_), resourceWriteTimes_(source.resourceWriteTimes_) {
    if (source.project_) project_ = std::make_unique<Project>(*source.project_);
    if (source.assets_) assets_ = std::make_unique<AssetDatabase>(*source.assets_);
    restore(source.snapshot());
    dirty_ = source.dirty_;
    animationPreview_ = source.animationPreview_;
}

EditTransaction::EditTransaction(EditorContext& document)
    : document_(document), candidate_(new EditorContext(EditorContext::TransactionCopy{}, document)) {}
void EditTransaction::commit(const std::string& mergeKey) {
    auto& target=document_;
    for(const auto index:candidate_->selectedNodes_)
        if(index>=candidate_->scene_.nodes.size())throw std::invalid_argument("Candidate selection is out of range");
    if(!candidate_->selectedNodes_.empty()&&candidate_->selectedNodeIndex_>=candidate_->scene_.nodes.size())
        throw std::invalid_argument("Candidate active selection is out of range");
    const bool assetsChanged=candidate_->assets_&&target.assets_&&candidate_->assets_->version()!=target.assets_->version();
    const bool changed=assetsChanged||target.documentContent()!=candidate_->documentContent()||target.prefabBaselines_!=candidate_->prefabBaselines_||target.prefabFingerprints_!=candidate_->prefabFingerprints_;
    const bool selection=target.selectedNodes_!=candidate_->selectedNodes_;
    if(!changed&&!selection)return;
    if(changed) {
        scene::validateRenderReferences(candidate_->scene_);
        RuntimeLifecycle validation;validation.loadScene(candidate_->scene_);
        validateRenderSettings(candidate_->renderSettings());
        std::set<std::string> nodeIds,lightIds;
        for(const auto& node:candidate_->scene_.nodes)nodeIds.insert(node.id);
        for(const auto& light:candidate_->scene_.lights) {
            light.shape.validate();
            if(light.id.empty()||!lightIds.insert(light.id).second||!nodeIds.count(light.nodeId)
                ||!std::isfinite(light.radius)||light.radius<=0||!std::isfinite(light.intensity)||light.intensity<0)
                throw std::invalid_argument("Invalid candidate light identity, reference or range");
            for(const auto channel:light.color)if(!std::isfinite(channel)||channel<0)
                throw std::invalid_argument("Invalid candidate light color");
        }
        std::set<std::string> resources;
        for(const auto& resource:candidate_->scene_.resources)
            if(resource.id.empty()||resource.type.empty()||resource.path.empty()||!resources.insert(resource.id).second)
                throw std::invalid_argument("Invalid candidate resource identity");
        const auto original=target.runtimeComponents(),components=candidate_->runtimeComponents();
        for(const auto& node:candidate_->scene_.nodes) {
            if(!node.resourceId.empty()&&!resources.count(node.resourceId))throw std::invalid_argument("Candidate node has an unknown resource");
            const auto& data=components.at(node.id);validateComponents(data);
            const auto previous=original.find(node.id);
            if(previous==original.end()||previous->second!=data)
                candidate_->validateComponentReferences(node,data,candidate_->scene_);
        }
        candidate_->rebuildEntities();candidate_->refreshSelectedTransform();
        const bool merge=!mergeKey.empty()&&target.mergeKey_==mergeKey&&target.mergeRevision_==target.revision_
            &&target.mergeSelection_==target.selectedNodes_&&!target.undoStack_.empty()&&!target.undoStack_.back().session;
        if(!merge)target.beginEdit();else ++target.revision_;
        // Creation may register an immutable project asset in the candidate.
        // Publish its database together with the document that refers to it.
        if(candidate_->assets_&&target.assets_&&candidate_->assets_->version()!=target.assets_->version())
            target.assets_=std::move(candidate_->assets_);
        target.importSummary_=candidate_->importSummary_;
        target.scene_=std::move(candidate_->scene_);target.components_=std::move(candidate_->components_);
        target.sourceLevel_=std::move(candidate_->sourceLevel_);target.resourceReferences_=std::move(candidate_->resourceReferences_);
        target.prefabBaselines_=std::move(candidate_->prefabBaselines_);target.prefabFingerprints_=std::move(candidate_->prefabFingerprints_);
        target.selectedNodeIndex_=candidate_->selectedNodeIndex_;target.selectedNodes_=std::move(candidate_->selectedNodes_);
        target.ecsWorld_.swap(candidate_->ecsWorld_);target.nodeEntities_=std::move(candidate_->nodeEntities_);
        target.gizmoTranslation_=candidate_->gizmoTranslation_;target.gizmoRotation_=candidate_->gizmoRotation_;target.gizmoScale_=candidate_->gizmoScale_;
        target.clearAnimationPreview();
        if(target.attachedRenderSettings_)*target.attachedRenderSettings_=target.scene_.renderSettings;
        target.refreshDirty();
        target.mergeKey_=mergeKey;target.mergeRevision_=target.revision_;target.mergeSelection_=target.selectedNodes_;
    }else {
        target.selectedNodeIndex_=candidate_->selectedNodeIndex_;target.selectedNodes_=candidate_->selectedNodes_;
        target.animationPreview_=candidate_->animationPreview_;
        target.refreshSelectedTransform();++target.revision_;target.mergeKey_.clear();
    }
}
void EditTransaction::validate(){
    scene::validateRenderReferences(candidate_->scene_);
    RuntimeLifecycle runtime;runtime.loadScene(candidate_->scene_);validateRenderSettings(candidate_->renderSettings());
    const auto components=candidate_->runtimeComponents();
    for(const auto& node:candidate_->scene_.nodes)candidate_->validateComponentReferences(node,components.at(node.id),candidate_->scene_);
}
}

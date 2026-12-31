#include "editor/commands/EditService.hpp"
#include "editor/commands/EditTransaction.hpp"
#include <algorithm>
#include <optional>
#include <set>
namespace azurerender {
struct EditService::ContinuousEdit {
    EditorContext::Snapshot initial;
    std::vector<EditorContext::Snapshot> undo,redo;
    DocumentVersion expected;
    std::string mergeKey;
    std::string sessionCommand;
    EditRegistry::Restore restoreSession;
    std::string sessionTarget;
    std::optional<std::uint64_t> assetVersion;
    // Window edits retain their document version. Only their latest
    // history entry can be merged or cancelled.
    std::shared_ptr<const EditorContext::SessionAction> sessionAction;
};
EditService::EditService(EditorContext& context,EditRegistry registry,Enabled enabled)
    :context_(context),registry_(std::move(registry)),enabled_(std::move(enabled)) {}
EditService::~EditService() { retireSessionHistory(); }
void EditService::retireSessionHistory() noexcept {
    continuous_.reset();
    // An externally shared document may outlive its views and services.
    for (auto* stack : {&context_.undoStack_, &context_.redoStack_})
        stack->erase(std::remove_if(stack->begin(), stack->end(), [&](const auto& s) {
            return s.session && s.session->owner == this;
        }), stack->end());
}
void EditService::endContinuousEdit() { continuous_.reset();context_.closeEditMerge(); }
std::size_t EditService::discardSessionHistory(const std::string& scope) {
    if (scope.empty()) throw EditRejection("A session history scope is required");
    // A continuous edit also owns copies of both stacks. End it at the
    // replacement boundary so cancelling a later gesture cannot resurrect them.
    endContinuousEdit();
    std::size_t count = 0;
    for (auto* stack : {&context_.undoStack_, &context_.redoStack_}) {
        const auto before = stack->size();
        stack->erase(std::remove_if(stack->begin(), stack->end(), [&](const auto& entry) {
            const auto& action = entry.session;
            return action && action->owner == this && action->scope == scope;
        }), stack->end());
        count += before - stack->size();
    }
    return count;
}
void EditService::deactivate() {
    endContinuousEdit();
    // Retain this document's undo/redo and previews. An inactive tab must
    // never replay a layout or diagnostic over changes made in another tab.
    for (auto* stack : {&context_.undoStack_, &context_.redoStack_})
        stack->erase(std::remove_if(stack->begin(), stack->end(), [this](const auto& s) {
            return s.session && s.session->owner == this && s.session->activeTabOnly;
        }), stack->end());
}
void EditService::cancelContinuousEdit() {
    if(!continuous_)return;
    if(context_.documentVersion()!=continuous_->expected ||
       (continuous_->sessionAction && (context_.undoStack_.empty() ||
            context_.undoStack_.back().session != continuous_->sessionAction)) ||
       (continuous_->assetVersion && *continuous_->assetVersion != context_.assetBindingVersion())) {
        continuous_.reset();throw EditRejection("Continuous edit became stale");
    }
    if (continuous_->restoreSession) continuous_->restoreSession();
    else context_.restore(continuous_->initial);
    context_.undoStack_=std::move(continuous_->undo);context_.redoStack_=std::move(continuous_->redo);
    if (!continuous_->sessionAction || !continuous_->sessionAction->activeTabOnly) ++context_.revision_;
    endContinuousEdit();
}
DocumentVersion EditService::version() const { return context_.documentVersion(); }
void EditService::recordSession(const EditRequest& request, const EditRegistry::Entry& entry,
                                const DocumentVersion& version, EditRegistry::Restore before,
                                EditRegistry::Restore after) {
    const auto& key = request.mergeKey;
    const bool continuous = !key.empty() && entry.history.mergeable;
    const auto target = continuous && !entry.history.targetField.empty()
        ? request.parameters.value(entry.history.targetField, std::string{}) : std::string{};
    std::optional<std::uint64_t> assetVersion;
    if (entry.history.assetBound) assetVersion = context_.assetBindingVersion();
    const bool merge = continuous && continuous_ && continuous_->restoreSession &&
        continuous_->sessionCommand == entry.descriptor.id && continuous_->mergeKey == key &&
        continuous_->sessionTarget == target && continuous_->assetVersion == assetVersion &&
        continuous_->expected == version && !context_.undoStack_.empty() &&
        context_.undoStack_.back().session == continuous_->sessionAction;
    std::unique_ptr<ContinuousEdit> checkpoint;
    if (continuous && !merge) {
        checkpoint = std::make_unique<ContinuousEdit>();
        checkpoint->undo = context_.undoStack_;
        checkpoint->redo = context_.redoStack_;
        checkpoint->mergeKey = key;
        checkpoint->sessionCommand = entry.descriptor.id;
        checkpoint->sessionTarget = target;
        checkpoint->assetVersion = assetVersion;
        checkpoint->restoreSession = before;
        checkpoint->expected = version;
    }
    auto action = std::make_shared<EditorContext::SessionAction>(EditorContext::SessionAction{
        this, merge ? continuous_->restoreSession : std::move(before), std::move(after), assetVersion,
        entry.history.activeTabOnly, entry.history.scope});
    if (merge) {
        context_.undoStack_.back().session = std::move(action);
    } else {
        EditorContext::Snapshot marker;
        marker.session = std::move(action);
        context_.pushHistory(std::move(marker));
        continuous_ = std::move(checkpoint);
    }
    // Window history participates in undo ordering without invalidating
    // requests based on the unchanged document.
    if (!entry.history.activeTabOnly) ++context_.revision_;
    context_.closeEditMerge();
    if (continuous_) {
        continuous_->sessionAction = context_.undoStack_.back().session;
        continuous_->expected.revision = context_.revision_;
    }
}
EditResult EditService::current(const std::string& command,nlohmann::json parameters,std::string mergeKey) {
    return run({{"frontend-"+std::to_string(++sequence_),command,std::move(parameters),{},std::move(mergeKey)}},false,true);
}
EditResult EditService::execute(const EditRequest& request) { return run({request},false); }
EditResult EditService::executeBatch(const std::vector<EditRequest>& requests) { return run(requests,true); }
EditResult EditService::run(const std::vector<EditRequest>& requests,bool batch,bool useCurrentVersion) {
    const auto before=context_.documentContent();
    EditResult result;result.version={context_.documentId_,context_.revision_,documentFingerprint(before)};
    try {
        if(requests.empty()||requests.size()>128)throw EditRejection("Edit request count exceeds its budget");
        std::vector<const EditRegistry::Entry*> entries;std::set<std::string> ids;
        for(const auto& request:requests) {
            if(!useCurrentVersion&&request.baseVersion!=result.version) { result.status=EditStatus::Stale;
                result.diagnostics.push_back({{"code","StaleVersion"},{"requestId",request.requestId}});return result; }
            if(request.requestId.empty()||!ids.insert(request.requestId).second)throw EditRejection("Invalid request identity");
            const auto* entry=registry_.find(request.commandId);
            if(!entry)throw EditRejection("Unknown operation: "+request.commandId);
            if(enabled_&&!enabled_(entry->descriptor))throw EditRejection("Operation requires an idle edit session");
            if(batch&&!entry->descriptor.transactional)throw EditRejection("Operation has external or session effects");
            EditRegistry::validate(request.parameters,entry->descriptor.parameters);entries.push_back(entry);
        }
        nlohmann::json after;
        if(batch||entries.front()->descriptor.transactional) {
            EditTransaction transaction(context_);
            auto values=nlohmann::json::array();
            for(std::size_t index=0;index<requests.size();++index) {
                const auto previous=transaction.candidate().documentContent();
                values.push_back(entries[index]->handler(transaction.candidate(),requests[index].parameters));
                if(!entries[index]->descriptor.modifiesDocument&&transaction.candidate().documentContent()!=previous)
                    throw EditRejection("Read-only operation modified the document");
            }
            const auto mergeKey=batch?std::string():requests.front().mergeKey;
            const bool continuing=continuous_&&!continuous_->restoreSession&&continuous_->mergeKey==mergeKey&&continuous_->expected==result.version
                &&context_.mergeKey_==mergeKey&&context_.mergeRevision_==context_.revision_
                &&context_.mergeSelection_==context_.selectedNodes_;
            std::unique_ptr<ContinuousEdit> checkpoint;
            if(!mergeKey.empty()&&!continuing&&transaction.candidate().documentContent()!=before)
                checkpoint=std::make_unique<ContinuousEdit>(ContinuousEdit{context_.snapshot(),context_.undoStack_,context_.redoStack_,result.version,mergeKey});
            transaction.commit(mergeKey);
            result.value=batch?values:values.front();
            after=context_.documentContent();
            if(checkpoint&&after!=before)continuous_=std::move(checkpoint);
            if(continuous_&&!continuous_->restoreSession&&!mergeKey.empty()&&continuous_->mergeKey==mergeKey&&after!=before)
                continuous_->expected=context_.documentVersion();
        }else {
            const auto& entry = *entries.front();
            const auto& request = requests.front();
            auto state=context_.snapshot();auto undo=context_.undoStack_,redo=context_.redoStack_;
            const auto dirty=context_.dirty_;const auto revision=context_.revision_;
            const auto preview=context_.animationPreview_;const auto writes=context_.resourceWriteTimes_;
            const auto mergeKey=context_.mergeKey_;const auto mergeRevision=context_.mergeRevision_;
            const auto mergeSelection=context_.mergeSelection_;const auto importSummary=context_.importSummary_;
            const auto capture = [&]() -> EditRegistry::Restore {
                if (!entry.checkpoint) return {};
                auto restore = entry.checkpoint(request.parameters);
                if (!restore) throw EditRejection("Missing session restoration");
                return restore;
            };
            const auto restore = capture();
            try {
                if(entries.front()->descriptor.modifiesDocument||entries.front()->descriptor.requiresIdle)context_.closeEditMerge();
                result.value=entries.front()->handler(context_,requests.front().parameters);
                after=context_.documentContent();
                if(!entries.front()->descriptor.modifiesDocument&&after!=before)
                    throw EditRejection("Read-only operation modified the document");
                if (restore) {
                    auto previous = restore;
                    auto next = capture();
                    // The selection pose is independent of per-node timelines.
                    // Only an operation that actually released it owns its history.
                    if (entry.history.assetBound && preview && !context_.animationPreview_) {
                        const auto pose = std::make_shared<const NodeAnimationFrame>(*preview);
                        previous = [this, pose, action = std::move(previous)] {
                            action();
                            const auto* selected = context_.selectedNode();
                            if (!context_.animationPreview_ && selected && selected->id == pose->node)
                                context_.animationPreview_ = *pose;
                        };
                        next = [this, pose, action = std::move(next)] {
                            action();
                            const auto& current = context_.animationPreview_;
                            if (current && current->node == pose->node && current->clip == pose->clip &&
                                current->time == pose->time && current->previousClip == pose->previousClip &&
                                current->previousTime == pose->previousTime && current->blend == pose->blend)
                                context_.clearAnimationPreview();
                        };
                    }
                    recordSession(request, entry, result.version, std::move(previous), std::move(next));
                }
            }catch(...) {
                context_.restore(std::move(state));context_.undoStack_=std::move(undo);context_.redoStack_=std::move(redo);
                context_.dirty_=dirty;context_.revision_=revision;context_.animationPreview_=preview;context_.resourceWriteTimes_=writes;
                context_.mergeKey_=mergeKey;context_.mergeRevision_=mergeRevision;context_.mergeSelection_=mergeSelection;
                context_.importSummary_=importSummary;
                if (restore) restore();
                throw;
            }
        }
        result.status=EditStatus::Applied;
        result.version={context_.documentId_,context_.revision_,documentFingerprint(after)};
        result.diff=nlohmann::json::diff(before,after);
    }catch(const EditRejection& error) {
        result.status=EditStatus::Rejected;result.diagnostics.push_back({{"code","RejectedOperation"},{"message",error.what()}});
    }catch(const std::exception& error) {
        result.status=EditStatus::Failed;result.diagnostics.push_back({{"code","OperationFailed"},{"message",error.what()}});
    }
    return result;
}
}

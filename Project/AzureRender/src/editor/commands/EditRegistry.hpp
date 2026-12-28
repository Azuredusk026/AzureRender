#pragma once
#include "editor/commands/EditContracts.hpp"
#include <functional>
#include <map>
#include <string>
namespace azurerender {
class EditorContext;
class EditorSession;
// Asset-bound checkpoints expire with the model data they reference. Continuous
// edits can also require the same string target in addition to a shared key.
struct SessionHistoryPolicy {
    bool assetBound = false;
    bool mergeable = true;
    std::string targetField;
    // Shared window and viewport state only belongs to the active tab.
    bool activeTabOnly = false;
    // A source can retire its own commands and dependent views on replacement.
    std::string scope;
};
class EditRegistry {
public:
    using Handler=std::function<nlohmann::json(EditorContext&,const nlohmann::json&)>;
    using Restore = std::function<void()>;
    using Checkpoint = std::function<Restore()>;
    using ParameterCheckpoint = std::function<Restore(const nlohmann::json&)>;
    struct Entry {
        EditDescriptor descriptor;
        Handler handler;
        ParameterCheckpoint checkpoint;
        SessionHistoryPolicy history;
    };
    void add(EditDescriptor descriptor,Handler handler);
    // A session edit owns its state outside the document. Checkpoints are
    // taken before and after the handler. Restoration may reject stale files.
    void addSession(EditDescriptor, Handler, Checkpoint, SessionHistoryPolicy = SessionHistoryPolicy{});
    void addSession(EditDescriptor, Handler, ParameterCheckpoint, SessionHistoryPolicy = SessionHistoryPolicy{});
    const Entry* find(const std::string& id) const;
    nlohmann::json describe() const;
    static void validate(const nlohmann::json& value,const nlohmann::json& schema);
private:
    std::map<std::string,Entry> entries_;
};
EditRegistry editorOperations(EditorSession& session);
void registerProposalOperations(EditRegistry& registry,EditorSession& session);
void registerDiagnosticOperations(EditRegistry& registry,EditorSession& session);
}

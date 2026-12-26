#pragma once
#include "editor/commands/EditContracts.hpp"
#include <functional>
#include <map>
namespace azurerender {
class EditorContext;
class EditorSession;
class EditRegistry {
public:
    using Handler=std::function<nlohmann::json(EditorContext&,const nlohmann::json&)>;
    using Restore = std::function<void()>;
    using Checkpoint = std::function<Restore()>;
    using ParameterCheckpoint = std::function<Restore(const nlohmann::json&)>;
    struct Entry { EditDescriptor descriptor; Handler handler; ParameterCheckpoint checkpoint; };
    void add(EditDescriptor descriptor,Handler handler);
    // A session edit owns its state outside the document. Checkpoints are
    // taken before and after the handler. Restoration may reject stale files.
    void addSession(EditDescriptor, Handler, Checkpoint);
    void addSession(EditDescriptor, Handler, ParameterCheckpoint);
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

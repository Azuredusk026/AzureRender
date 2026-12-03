#pragma once
#include "assets/scene/SceneExchange.hpp"
#include <nlohmann/json.hpp>
namespace azurerender {
class EditorContext;class EditorSession;class EditRegistry;
class SceneImportService {
public:
 // Called on a transaction candidate. The caller owns commit and rollback.
 static nlohmann::json apply(EditorContext& context,const SceneImportProposal& proposal);
 static nlohmann::json collisionBindings(EditorContext& context,const nlohmann::json& args,bool apply);
 static nlohmann::json residualBindings(EditorContext& context,const nlohmann::json& args,bool apply);
 // Uses the editor task service: worker parsing, cancellation, main-thread commit.
 static std::string start(EditorSession& session,const std::filesystem::path& source);
private:
 struct CollisionPreview;
 static nlohmann::json collisionBindings(EditorContext&,const nlohmann::json&,bool,CollisionPreview*);
 friend void registerSceneImportOperations(EditRegistry&,EditorSession&);
};
void registerSceneImportOperations(EditRegistry& registry,EditorSession& session);
}

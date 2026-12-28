#pragma once

#include "editor/commands/EditRegistry.hpp"
#include <utility>

namespace azurerender::editor_commands {
using Json = nlohmann::json;

// The composition root owns the registry. Groups register handlers there
// without keeping a reference to these short-lived schema values.
struct ParameterTypes {
    Json text = {{"type", "string"}};
    Json boolean = {{"type", "boolean"}};
    Json integer = {{"type", "integer"}};
    Json number = {{"type", "number"}};
    Json vector = {{"type", "array"}, {"minItems", 3}, {"maxItems", 3}, {"items", number}};
};

inline Json schema(Json fields = Json::object(), Json required = Json::array()) {
    return {{"type", "object"}, {"properties", std::move(fields)}, {"required", std::move(required)}};
}

class DocumentOperations {
public:
    explicit DocumentOperations(EditRegistry& registry) : registry_(registry) {}

    template<typename Handler>
    void operator()(const std::string& id, Json parameters, Handler handler) const {
        registry_.add({id, 1, std::move(parameters), true, true, true},
            [handler = std::move(handler)](EditorContext& context, const Json& args) -> Json {
                handler(context, args);
                return nullptr;
            });
    }

private:
    EditRegistry& registry_;
};

void registerSceneEdits(EditRegistry& registry, EditorSession& session, const ParameterTypes& types);
void registerContentEdits(EditRegistry& registry, EditorSession& session, const ParameterTypes& types);
} // namespace azurerender::editor_commands

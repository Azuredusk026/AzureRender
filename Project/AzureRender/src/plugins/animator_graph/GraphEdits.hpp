#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace azurerender::animator_graph {
using Json = nlohmann::json;

inline std::size_t layerCount(const Json& document) {
    return 1 + (document.contains("graphLayers") ? document.at("graphLayers").size() : 0);
}

template<class T> T& graphAt(T& document, std::size_t layer) {
    return layer ? document.at("graphLayers").at(layer-1).at("graph") : document;
}

inline std::string layerName(const Json& document, std::size_t layer) {
    return layer ? document.at("graphLayers").at(layer-1).at("id").get<std::string>() : "Base";
}

inline std::string anyGroup(const Json& transition) {
    return transition.value("editorAnyState", "");
}

Json defaultValue(const std::string& type, bool condition = false);
Json firstCondition(const Json& parameter);
Json simpleGraph(const std::string& initial, unsigned clip);
void applyGraphEdit(Json& document, const std::string& action, const Json& args);
void validateEditorFields(const Json& document);
// Validate a proposed edge against the expanded state machine, including wildcard sources.
std::string transitionProblem(const Json& graph, const std::string& from, const std::string& to,
                              bool any, const Json* replaced = nullptr);

struct EdgeRef {
    std::string table;
    std::size_t index = 0;
};
std::vector<EdgeRef> visibleEdges(const Json& graph);
}

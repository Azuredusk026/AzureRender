#pragma once

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <string>

namespace azurerender {
class EditorSession;
struct EditorPanelUi;

namespace story {
class GraphView;

// Frame-local capability shared by inspector fields and the graph. A draft
// only keeps values and stable names. It owns neither UI nor session objects.
struct NodeEdit {
    EditorSession& session;
    const EditorPanelUi& ui;
    const std::string& id;
    std::string& error;
    std::uint64_t& revision;
    std::string* locate=nullptr;
    bool apply(const std::string& operation, nlohmann::json request, const std::string& merge = {}) const;
    void patch(const std::string& field, const nlohmann::json& value, const std::string& merge = {}) const;
};

void drawRoute(const NodeEdit& edit, const GraphView& graph, const nlohmann::json& nodes,
               const nlohmann::json& edge, const std::string& output = {});
} // namespace story
} // namespace azurerender

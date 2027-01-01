#pragma once
#include "StoryNodeEdit.hpp"
#include <imgui.h>
#include <nlohmann/json.hpp>

namespace azurerender::story {
class CommandPanel {
public:
    // A successful insertion returns the new selection. Only the workspace
    // changes focus or seeks a document.
    std::string create(const NodeEdit&,GraphView&,const nlohmann::json& document);
    void inspect(const NodeEdit&,const GraphView&,const nlohmann::json& call,const nlohmann::json& nodes);
private:
    ImGuiTextFilter search_;
    std::string node_;
    std::uint64_t revision_=0;
    nlohmann::json params_;
};
} // namespace azurerender::story

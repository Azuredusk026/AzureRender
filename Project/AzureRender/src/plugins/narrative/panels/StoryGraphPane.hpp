#pragma once

#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender::ui { struct NodeGraphCanvasState; }
namespace azurerender::story {
struct NodeEdit;
class GraphView;
using SelectLine = std::function<void(const std::string&)>;

void drawOutline(const NodeEdit&, const nlohmann::json& document, const nlohmann::json& line,
                 bool layered, const SelectLine&);
void drawGraphPane(const NodeEdit&, const nlohmann::json& document, GraphView&,
                   ui::NodeGraphCanvasState&, std::string& search, std::string& pinned, const SelectLine&);
} // namespace azurerender::story

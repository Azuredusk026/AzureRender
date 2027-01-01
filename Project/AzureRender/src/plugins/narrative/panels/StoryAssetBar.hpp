#pragma once
#include <imgui.h>
#include <nlohmann/json_fwd.hpp>

namespace azurerender::story {
struct NodeEdit;
enum class Tool;

class AssetBar {
public:
    void empty(const NodeEdit&,bool idle);
    bool bound(const NodeEdit&,const nlohmann::json& snapshot,bool idle);
    void menu(const NodeEdit&,Tool& action) const;
    bool dialogs(const NodeEdit&,Tool action);
private:
    ImGuiTextFilter filter_;
    bool picker(const NodeEdit&);
};
} // namespace azurerender::story

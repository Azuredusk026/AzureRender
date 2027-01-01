#pragma once
#include <imgui.h>
#include <nlohmann/json_fwd.hpp>

namespace azurerender::story {
struct NodeEdit;

class AssetBar {
public:
    void empty(const NodeEdit&,bool idle);
    bool bound(const NodeEdit&,const nlohmann::json& snapshot,bool idle);
private:
    ImGuiTextFilter filter_;
    bool picker(const NodeEdit&);
};
} // namespace azurerender::story

#pragma once

#include "editor/EditorSession.hpp"
#include "editor/graph/MaterialGraphModel.hpp"
#include "ui/AdvancedInfo.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace azurerender {
// Field keys are part of the material format. Use display text only at the UI boundary.
inline const char* materialFieldLabel(const std::string& key) {
    static const std::map<std::string, const char*> titles = {
        {"attenuationColor", "衰减颜色"},
        {"attenuationDistance", "衰减距离"},
        {"baseColor", "表面基础色"},
        {"doubleSided", "双面渲染"},
        {"emissiveStrength", "自发光强度"},
        {"ior", "折射率"},
        {"metallicRoughness", "金属度与粗糙度"},
        {"rimAmount", "边缘光强度"},
        {"specularAmount", "高光强度"},
        {"thickness", "厚度"},
        {"toonAmount", "卡通着色强度"},
        {"transmission", "透射率"},
    };
    const auto found = titles.find(key);
    return ui::tr(found == titles.end() ? key.c_str() : found->second);
}

template<class Observe, class Copy>
void materialGraphCanvas(EditorSession& session, const std::string& asset, const nlohmann::json& document,
                         float scale, const Observe& observe, const Copy& copy) {
    const auto material = MaterialData::parse(document);
    auto graph = material.authoringGraph.is_null() ? MaterialGraphModel::fromMaterial(material).encode()
                                                   : material.authoringGraph;
    auto& nodes = graph.at("nodes");
    auto& links = graph.at("links");
    // Use the connected parameter and a stable ordinal. Node identities stay in the graph data.
    std::map<std::string, std::string> labels;
    for (const auto& link : links) {
        auto slot = link.at("slot").get<std::string>();
        if (slot.rfind("textures.", 0) == 0) slot.erase(0, 9);
        labels.emplace(link.at("source").get<std::string>(), materialFieldLabel(slot));
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes.at(i);
        auto& label = labels[node.at("id").get_ref<const std::string&>()];
        if (node.at("kind") == "output") label = ui::tr("材质输出");
        else {
            if (label.empty()) label = ui::tr(node.at("kind") == "texture" ? "纹理节点" : "数值节点");
            label += " · " + std::to_string(i + 1);
        }
    }

    ImGui::PushID(asset.c_str());
    auto* storage = ImGui::GetStateStorage();
    const auto key = ImGui::GetID("selected-node");
    auto selected = std::clamp(storage->GetInt(key, 0), 0, static_cast<int>(nodes.size()) - 1);
    const auto theme = ui::ThemeTokens::dark();
    bool changed = false;
    ImGui::TextWrapped("%s", ui::tr("单击选择节点，拖动调整布局。在下方选择参数输入。"));
    ImGui::BeginChild("##material-canvas", {0, 260*scale}, true, ImGuiWindowFlags_HorizontalScrollbar);
    const auto origin = ImGui::GetCursorScreenPos();
    const auto position = [&](const nlohmann::json& node) {
        const auto& at = node.at("position");
        return ImVec2(origin.x + at[0].get<float>() * scale, origin.y + at[1].get<float>() * scale);
    };
    auto* draw = ImGui::GetWindowDrawList();
    const auto output = std::find_if(nodes.begin(), nodes.end(), [](const auto& n) { return n.at("kind") == "output"; });
    const ImVec2 size{150*scale, 50*scale};
    for (const auto& link : links) {
        const auto source = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.at("id") == link.at("source"); });
        auto a = position(*source), b = position(*output);
        a.x += size.x;
        a.y += size.y/2;
        b.y += size.y/2;
        draw->AddBezierCubic(a, {a.x + 60*scale, a.y}, {b.x - 60*scale, b.y}, b,
                             ImGui::GetColorU32(theme.accent), 2*scale);
    }
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        auto& node = nodes.at(i);
        const auto& id = node.at("id").get_ref<const std::string&>();
        auto p = position(node);
        ImGui::PushID(id.c_str());
        ImGui::SetCursorScreenPos(p);
        if (ImGui::InvisibleButton("node", size) || ImGui::IsItemActivated()) {
            selected = i;
            storage->SetInt(key, selected);
        }
        observe("material.graph.node." + std::to_string(i));
        if (selected == i) observe("material.graph.selected." + std::to_string(i));
        const bool hovered = ImGui::IsItemHovered();
        if (hovered || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        if (ImGui::IsItemActive() || ImGui::IsItemDeactivated()) {
            const auto delta = ImGui::GetMouseDragDelta();
            if (std::abs(delta.x) + std::abs(delta.y) > 1) {
                p.x = std::max(origin.x, p.x + delta.x);
                p.y = std::max(origin.y, p.y + delta.y);
                if (ImGui::IsItemDeactivated()) {
                    node["position"] = {(p.x - origin.x)/scale, (p.y - origin.y)/scale};
                    changed = true;
                }
            }
        }
        const ImVec2 end{p.x + size.x, p.y + size.y};
        draw->AddRectFilled(p, end, ImGui::GetColorU32(selected == i ? theme.selected :
                            hovered ? theme.hover : theme.control), 5*scale);
        draw->AddRect(p, end, ImGui::GetColorU32(selected == i ? theme.accent : theme.border), 5*scale);
        const auto& label = labels.at(id);
        draw->PushClipRect(p, end, true);
        draw->AddText({p.x + 8*scale, p.y + (size.y - ImGui::GetFontSize())*.5F},
                      ImGui::GetColorU32(theme.text), label.c_str());
        draw->PopClipRect();
        if (hovered) ImGui::SetTooltip("%s", label.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();

    ui::advancedInfo("material.graph.advanced", observe, [&] {
        const auto& id = nodes.at(selected).at("id").get_ref<const std::string&>();
        ui::readOnlyInfo(ui::tr("节点标识"), id, "material.graph.copy-id", observe, copy);
    });
    for (const auto& field : material.parameters.items()) {
        const auto found = std::find_if(links.begin(), links.end(), [&](const auto& link) { return link.at("slot") == field.key(); });
        const auto current = found == links.end() ? std::string{} : found->at("source").get<std::string>();
        const auto title = std::string(materialFieldLabel(field.key())) + " " + ui::tr("input") + "###" + field.key() + "-input";
        if (!ImGui::BeginCombo(title.c_str(), current.empty() ? ui::tr("Default") : labels.at(current).c_str())) continue;
        if (ImGui::Selectable(ui::tr("Default"), current.empty()) && !current.empty()) {
            links.erase(found);
            changed = true;
        }
        for (const auto& node : nodes) {
            if (node.at("kind") != "value" || node.at("value").type() != field.value().type()) continue;
            const auto& id = node.at("id").get_ref<const std::string&>();
            if (ImGui::Selectable(labels.at(id).c_str(), current == id) && current != id) {
                links.erase(std::remove_if(links.begin(), links.end(), [&](const auto& link) {
                    return link.at("slot") == field.key();
                }), links.end());
                links.push_back({{"source", id}, {"target", "output"}, {"slot", field.key()}});
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    if (changed || (material.authoringGraph.is_null() && ui::button(ui::tr("保存节点图"))))
        session.edit("material.graph", {{"asset", asset}, {"graph", graph}});
    ImGui::PopID();
}
} // namespace azurerender

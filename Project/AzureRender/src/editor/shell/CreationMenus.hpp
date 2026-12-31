#pragma once
#include "editor/EditorSession.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
#include <map>
#include <string_view>
#include <vector>

namespace azurerender::studio {

// Reserve the last slot for overflow only when another page is necessary.
template<class Draw>
void menuPage(std::size_t count, const Draw& draw, std::size_t first = 0, std::size_t slots = 8) {
    const auto end = count - first > slots ? first + slots - 1 : count;
    for (auto i = first; i < end; ++i) draw(i);
    if (end < count && ImGui::BeginMenu(ui::tr("更多"))) {
        menuPage(count, draw, end);
        ImGui::EndMenu();
    }
}

struct ComponentChoice {
    std::string type, label;
    const char* unavailable = nullptr;
};
using ComponentGroups = std::map<std::string, std::vector<ComponentChoice>>;

inline const char* componentLabel(const std::string& label) {
    return ui::tr(label == "azure.scene-sampling" ? "场景采样" : label.c_str());
}

template<class Context>
ComponentGroups componentChoices(const Context& context, const std::string& owner,
                                 const ImGuiTextFilter* filter = nullptr) {
    ComponentGroups groups;
    const auto has = [&](const std::string& type) { return !context.componentData(owner, type).is_null(); };
    const auto& registry = runtimeComponentRegistry();
    for (const auto& [type, descriptor] : registry.metadata().types()) {
        const auto info = registry.describe(type);
        if (!info.at("removable").get<bool>() || has(type)) continue;
        const auto& label = info.at("label").get_ref<const std::string&>();
        const auto& category = info.at("category").get_ref<const std::string&>();
        if (filter && filter->IsActive()) {
            const auto terms = label + " " + componentLabel(label) + " " + type + " " + category + " " + ui::tr(category.c_str());
            if (!filter->PassFilter(terms.c_str())) continue;
        }
        ComponentChoice option{type, componentLabel(label)};
        for (const auto& other : info.at("conflicts"))
            if (has(other.get<std::string>())) option.unavailable = "与现有组件冲突，请使用单独的对象。";
        for (const auto& required : info.at("requires"))
            if (!has(required.get<std::string>())) option.unavailable = "请先添加所需的依赖组件。";
        if (!option.unavailable || filter) groups[category].push_back(std::move(option));
    }
    return groups;
}

template<class Observer>
void components(EditorSession& session, const Observer& observe) {
    const auto& context = session.context();
    if (!context.isProject() || context.selectedNodes().size() != 1) {
        ImGui::TextDisabled("%s", ui::tr(context.isProject() ? "请只选择一个对象，再添加组件。" : "请先打开项目。"));
        return;
    }
    const auto groups = componentChoices(context, context.selectedNode()->id);
    if (groups.empty()) ImGui::TextDisabled("%s", ui::tr("没有可添加的组件"));
    menuPage(groups.size(), [&](std::size_t index) {
        const auto& [category, options] = *std::next(groups.begin(), index);
        const bool open = ImGui::BeginMenu(ui::tr(category.c_str()));
        observe("menu.component." + category);
        if (!open) return;
        menuPage(options.size(), [&](std::size_t i) {
            const auto& option = options[i];
            if (ImGui::MenuItem((option.label + "##" + option.type).c_str()))
                session.edit("component.add", {{"type", option.type}});
            observe("component.add." + option.type);
        });
        ImGui::EndMenu();
    });
}

template<class Observer, class Focus>
void objects(EditorSession& session, const Observer& observe, const Focus& focus) {
    const auto presets = session.nodePresets().describe();
    const auto* selected = session.context().selectedNode();
    const auto parent = selected ? selected->id : std::string{};
    const auto create = [&](const nlohmann::json& preset) {
        const auto& id = preset.at("id").get_ref<const std::string&>();
        const auto& label = preset.at("label").get_ref<const std::string&>();
        if (ImGui::MenuItem(ui::tr(label.c_str()))) {
            if (session.edit("node.create-preset", {{"preset", id}, {"parent", parent}}))
                focus("outliner");
        }
        observe("preset." + id);
    };
    struct Category { const char* id; const char* label; };
    constexpr Category categories[] = {{"geometry", "基础几何"}, {"lights", "灯光"},
        {"cameras", "相机"}, {"ui", "2D / 界面"}, {"other", "其他物体"}};
    std::array<std::vector<const nlohmann::json*>, std::size(categories)> entries;
    for (const auto& preset : presets) {
        const auto& id = preset.at("id").get_ref<const std::string&>();
        if (id == "empty") { create(preset); continue; }
        const auto& types = preset.at("components");
        const auto contains = [&](const char* type) { return std::find(types.begin(), types.end(), type) != types.end(); };
        const bool geometry = id == "cube" || id == "plane" || id == "sphere" ||
                              id == "cylinder" || id == "capsule" || id == "torus";
        const unsigned group = geometry ? 0 : !preset.at("lights").empty() ? 1 :
            contains("azure.camera") || contains("azure.third-person-camera") ? 2 : contains("azure.game-ui") ? 3 : 4;
        entries[group].push_back(&preset);
    }
    ImGui::Separator();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].empty()) continue;
        const auto& group = categories[i];
        const bool open = ImGui::BeginMenu(ui::tr(group.label));
        observe(std::string("menu.objects.") + group.id);
        if (open) {
            menuPage(entries[i].size(), [&](auto j) { create(*entries[i][j]); });
            ImGui::EndMenu();
        }
    }
    ImGui::Separator();
    const bool open = ImGui::BeginMenu(ui::tr("预制体"));
    observe("menu.objects.prefabs");
    if (open) {
        if (ImGui::MenuItem(ui::tr("预制体制作"))) focus("prefabs");
        observe("menu.prefabs.author");
        if (session.context().isProject()) {
            const auto result = session.edit("assets.catalog", {{"type", "prefab"}});
            if (result && !result.value.empty()) {
                ImGui::Separator();
                menuPage(result.value.size(), [&](auto i) {
                    const auto& row = result.value[i];
                    const auto path = std::filesystem::u8path(row.at("path").template get<std::string>());
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::MenuItem(path.stem().u8string().c_str()))
                        session.edit("asset.place", {{"asset", row.at("id")}, {"origin", {0,5,0}}, {"direction", {0,-1,0}}});
                    observe("menu.prefabs.place." + std::to_string(i));
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.u8string().c_str());
                    ImGui::PopID();
                }, 0, 7);
            }
        }
        ImGui::EndMenu();
    }
}
} // namespace azurerender::studio

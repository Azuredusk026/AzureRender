#ifdef AZURERENDER_HAS_IMGUI
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/environment/StudioLightPicker.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"
#include "ui/Widgets.hpp"
#include "editor/properties/PropertyWidgets.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender {

void ImGuiEditorLayer::drawEnvironmentPanel(PanelContext& context) {
    using ui::tr;
    if (!ImGui::Begin(tr("环境###environment"),workspace_.open("environment"))) {
        ImGui::End();
        return;
    }
    ImGui::BeginDisabled(session_->playing() || session_->building());
    const auto sky = context.view().renderSettings().sky;
    const bool selected = sky.world.selected();
    const auto edit = [&](const nlohmann::json& values, std::string merge = {}) {
        session_->edit("render.settings", {{"values",values}}, std::move(merge));
    };
    const auto row = [&](const char* label, const auto& draw) {
        const auto width = ImGui::GetContentRegionAvail().x;
        const float column = ui::language() == ui::Language::English ? 117*dpi_ : 86*dpi_;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(tr(label));
        if (width > column + 96*dpi_) ImGui::SameLine(column);
        ImGui::SetNextItemWidth(-1.F);
        draw();
    };
    const auto control = [&](const char* key, float value, const char* format, bool world = false,
                             float scale = 1.F, const char* label = nullptr) {
        const auto& field = renderEnvironmentProperty(key, world ? kWorldEnvironmentType : kRenderEnvironmentType);
        value *= scale;
        const float lo = static_cast<float>(field.minimum)*scale, hi = static_cast<float>(field.maximum)*scale;
        row(label ? label : field.label.c_str(), [&] {
            const auto id = std::string("environment.") + key;
            ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;
            if (std::string_view(key) == "skyIntensity") flags |= ImGuiSliderFlags_Logarithmic;
            if (ImGui::SliderFloat(("##" + id).c_str(),&value,lo,hi,format,flags)) {
                if (world)
                    edit({{"worldEnvironment",{{"schemaVersion",WorldEnvironment::kSchemaVersion},{key,value/scale}}}},id);
                else edit({{key,value/scale}},id);
            }
            observeWidget(id);
            if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        });
    };

    // Keep the light controls and camera controls together on short docks.
    const bool compact = ImGui::GetWindowHeight() < 490.F * dpi_;
    if (compact) {
        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {style.FramePadding.x, 2.F * dpi_});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {style.ItemSpacing.x, 2.F * dpi_});
    }
    ImGui::SeparatorText(tr("环境光"));
    try {
        if (studioLights_) studioLights_->draw(*session_,sky,dpi_,[this](const auto& id){ observeWidget(id); });
    } catch (const std::exception& error) {
        ui::resultMessage(error.what(),true);
    }
    ImGui::Spacing();
    control("skyIntensity",sky.intensity,"%.2f x",false,1.F,selected ? "照明强度" : "天空亮度");
    if (selected || sky.mode != SkyMode::Solid)
        control("skyRotation",sky.rotationDegrees,"%.0f°",false,1.F,"环境旋转");
    ImGui::Spacing();
    ImGui::SeparatorText(tr("相机背景"));
    row("背景类型", [&] {
        int mode = static_cast<int>(sky.mode);
        if (ui::combo("##sky-mode",&mode,"程序天空\0环境贴图\0纯色\0"))
            edit({{"skyMode",mode}});
        observeWidget("environment.mode");
    });
    if (selected && sky.mode == SkyMode::Environment) {
        control("backgroundExposure",sky.world.backgroundExposure,"%+.2f EV",true);
        control("backgroundBlur",sky.world.backgroundBlur,"%.0f%%",true,100.F);
        control("backgroundOpacity",sky.world.backgroundOpacity,"%.0f%%",true,100.F);
    }
    if (sky.mode == SkyMode::Solid || (selected && sky.world.backgroundOpacity < 1.F)) {
        row("背景颜色", [&] {
            auto color = sky.color;
            if (ImGui::ColorEdit3("##sky-color",color.data(),ImGuiColorEditFlags_NoInputs))
                edit({{"skyColor",color}},"sky-color");
            observeWidget("environment.color");
        });
    }
    ImGui::Spacing();
    if (ui::button(tr("重置参数###reset-world"))) {
        WorldEnvironment world;
        world.studioLight = sky.world.studioLight;
        edit({{"skyIntensity",1.F},{"skyRotation",0.F},{"skyColor",SkySettings{}.color},
              {"skyMode",selected ? 1 : 0},{"worldEnvironment",encodeWorldEnvironment(world)}});
    }
    observeWidget("environment.reset");
    const float actionWidth = ImGui::GetItemRectSize().x + ImGui::GetStyle().ItemSpacing.x + ui::buttonWidth(tr("场景渲染…"));
    if (ImGui::GetContentRegionAvail().x >= actionWidth) ImGui::SameLine();
    if (ui::button(tr("场景渲染…"))) {
        workspace_.showSettings(EditorSettingsPage::SceneRendering);
        ImGui::SetWindowFocus(tr("设置###settings"));
    }
    observeWidget("environment.rendering");
    if (compact) ImGui::PopStyleVar(2);
    drawEnvironmentComponents(context);
    ImGui::EndDisabled();
    ImGui::End();
}

void ImGuiEditorLayer::drawEnvironmentComponents(PanelContext& context) {
    const auto& view = context.view();
    const auto owners = context.selection().selected();
    if (view.isProject() && !owners.empty()) {
        const auto& registry = runtimeComponentRegistry();
        for (const auto& [type, descriptor] : registry.metadata().types()) {
            if (registry.describe(type).at("category") != "环境渲染") continue;
            const auto fields = PropertyEditorRegistry::selection(view, owners, type);
            if (fields.empty()) continue;
            const auto label = registry.describe(type).at("label").get<std::string>();
            ImGui::PushID(type.c_str());
            if (ImGui::CollapsingHeader(label.c_str())) {
                const auto defaults = registry.defaults(type).at("data");
                for (const auto& field : descriptor.properties) {
                    if (!field.toolVisible) continue;
                    ImGui::PushID(field.name.c_str());
                    const auto& state = fields.at(field.name);
                    ImGui::BeginDisabled(!state.at("editable").get<bool>());
                    const auto event = ui::propertyEditor(field, state, defaults.at(field.name), dpi_, [](const auto&) {});
                    ImGui::EndDisabled();
                    if (event.cancelled) session_->edit("history.cancel-edit");
                    else if (event.changed) {
                        nlohmann::json args = {{"nodes", owners}, {"type", type}, {"field", field.name}, {"value", event.value}};
                        if (event.axis) args["axis"] = *event.axis;
                        session_->edit("component.batch-field", args, "property:" + type + ":" + field.name);
                    }
                    if (event.ended && !event.cancelled) session_->edit("history.end-edit");
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
    }
}

} // namespace azurerender
#endif

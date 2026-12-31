#include "ui/localization/Localization.hpp"
#include "UiCatalogPanel.hpp"
#include "ui/Widgets.hpp"
#include "ui/BrandMark.hpp"
#include "ui/Containers.hpp"
namespace azurerender {
void drawUiCatalog(bool* open, const std::function<void(const std::string&)>& observe) {
    ui::WindowScope window(ui::tr("控件目录###ui-catalog"), open);if(!window)return;
    ui::brandMark(48);ui::sectionHeading(ui::tr("公共控件与状态"),ui::tr("项目中心与编辑器共享此设计系统。"));
    for(auto variant:{ui::ButtonVariant::Default,ui::ButtonVariant::Primary,ui::ButtonVariant::Toolbar,ui::ButtonVariant::Danger}){
        ImGui::PushID(static_cast<int>(variant));
        auto* storage = ImGui::GetStateStorage();
        const auto key = ImGui::GetID("sample-selection");
        const int selected = storage->GetInt(key, 1);
        for (int index = 0; index < 2; ++index) {
            ImGui::PushID(index);
            ui::ButtonOptions options;
            options.variant = variant;
            options.selected = index == selected;
            if (ui::button(ui::tr(options.selected ? "选中状态" : "普通状态"), options))
                storage->SetInt(key, index == selected ? -1 : index);
            observe("catalog." + std::to_string(static_cast<int>(variant)) + "." +
                    std::to_string(index) + (options.selected ? ".selected" : ".normal"));
            ImGui::PopID();
            ImGui::SameLine();
        }
        ImGui::TextDisabled("%s", ui::tr("禁用状态"));
        ImGui::PopID();
    }
    for(auto kind:{ui::StatusKind::Neutral,ui::StatusKind::Info,ui::StatusKind::Warning,ui::StatusKind::Error,ui::StatusKind::Success})ui::statusText(ui::tr("带文字说明的状态反馈"),kind);
}
}

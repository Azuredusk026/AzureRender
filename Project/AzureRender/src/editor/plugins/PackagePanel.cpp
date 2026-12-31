#include "editor/plugins/EditorPlugins.hpp"
#include "editor/EditorSession.hpp"
#include "editor/PanelContext.hpp"
#include "ui/Containers.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include <imgui.h>

namespace azurerender {
namespace {
using Json=nlohmann::json;
const char* field(const Json& row,const char* name) {
    return row.at(name).get_ref<const std::string&>().c_str();
}

class PackagePanel final : public IEditorPanel {
    EditorSession& session_;
    ImGuiTextFilter filter_;
    PackagePanelState& state_;
    bool firstFrame_=true;
public:
    PackagePanel(EditorSession& session,PackagePanelState& state)
        : session_(session), filter_(state.search.c_str()), state_(state) {}
    std::string_view id() const noexcept override { return "package-manager"; }
    std::string_view title() const noexcept override { return "包管理器 / Package Manager"; }
    void draw(PanelContext& context) override {
        const auto& uiState=context.ui();
        const float d=uiState.dpi;
        const auto* viewport=ImGui::GetMainViewport();
        ImGui::SetNextWindowSize({std::min(800*d,viewport->WorkSize.x*.92F),
                                  std::min(756*d,viewport->WorkSize.y*.88F)},ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(viewport->GetCenter(),ImGuiCond_Appearing,{.5F,.5F});
        // A package change rebuilds the dock tree while this window is open.
        ImGui::SetNextWindowDockID(0,ImGuiCond_Always);
        if (firstFrame_) {
            ImGui::SetNextWindowFocus();
            firstFrame_=false;
        }
        ui::WindowScope window("包管理器 / Package Manager###package-manager",
                               session_.workspace().open("package-manager"), ImGuiWindowFlags_NoDocking);
        if (!window) return;
        const auto& plugins=session_.plugins();
        const auto& data=plugins.packageReport();
        const auto& rows=data.at("packages");
        ImGui::TextUnformatted(session_.context().project().name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("  %zu / %zu 已启用", data.at("active").size(),rows.size());
        ImGui::SetNextItemWidth(std::max(100*d,ImGui::GetContentRegionAvail().x-138*d));
        if (ImGui::InputTextWithHint("##filter","搜索包名、ID 或用途",filter_.InputBuf,sizeof(filter_.InputBuf))) {
            filter_.Build();
            state_.search=filter_.InputBuf;
        }
        uiState.observe("package.search");
        ImGui::SameLine();
        ImGui::Checkbox("仅显示已启用",&state_.enabledOnly);
        uiState.observe("package.enabled-only");
        if (!plugins.packageError().empty())
            ImGui::TextWrapped("%s",plugins.packageError().c_str());
        else if (!data.at("warnings").empty())
            for (const auto& warning : data.at("warnings")) ImGui::TextWrapped("%s",warning.get_ref<const std::string&>().c_str());
        else ImGui::TextDisabled("更改自动写入当前工程，其他工程不受影响。");
        ImGui::Separator();
        ImGui::BeginChild("##packages");
        unsigned matches=0;
        const auto& theme=ui::ThemeTokens::dark();
        for (const auto& row : rows) {
            const bool enabled=row.at("enabled");
            if (state_.enabledOnly && !enabled) continue;
            const std::string key=field(row,"id");
            const auto name=std::string(field(row,"chinese"))+" / "+field(row,"english");
            if (!filter_.PassFilter((name+" "+key+" "+field(row,"summary")).c_str())) continue;
            ++matches;
            ImGui::PushID(key.c_str());
            const float buttonWidth=82*d;
            const float x=ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-buttonWidth;
            const auto top=ImGui::GetCursorPosY();
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(std::max(x-14*d,ImGui::GetCursorPosX()+110*d));
            ImGui::TextColored(enabled ? theme.accent : theme.text,"%s",name.c_str());
            ImGui::TextDisabled("%s   v%s   ·   %s",key.c_str(),field(row,"version"),enabled?"已启用":"未启用");
            ImGui::TextUnformatted(field(row,"summary"));
            std::string deps;
            for (const auto& dep : row.at("dependencies")) {
                if (!deps.empty()) deps+=", ";
                deps+=dep.get_ref<const std::string&>();
            }
            ImGui::TextDisabled("依赖  %s",deps.empty()?"无":deps.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();
            const float bottom=ImGui::GetCursorPosY();
            ImGui::SetCursorPos({x,top+ImGui::GetTextLineHeight()});
            const bool click=ui::button(enabled?"停用":"启用",{enabled?ui::ButtonVariant::Default:ui::ButtonVariant::Primary,
                false,plugins.pending(),{}, {buttonWidth,0}});
            if (ImGui::IsItemVisible()) uiState.observe("package.toggle."+key);
            if (click) session_.edit("package.set",{{"id",key},{"enabled",!enabled}});
            ImGui::SetCursorPosY(bottom);
            ImGui::Separator();
            ImGui::PopID();
        }
        if (!matches) ImGui::TextDisabled("没有符合条件的包。");
        ImGui::EndChild();
    }
};
}
std::unique_ptr<IEditorPanel> makePackagePanel(EditorSession& session,PackagePanelState& state) {
    return std::make_unique<PackagePanel>(session,state);
}
} // namespace azurerender

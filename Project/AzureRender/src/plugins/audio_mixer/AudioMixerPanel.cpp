#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include "ui/UiScopes.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::audio_mixer {
using Style = ui::ButtonVariant;
namespace {
class Panel final : public IEditorPanel {
public:
    explicit Panel(EditorSession& session) : session_(session) {}
    std::string_view id() const noexcept override { return "audio-mixer"; }
    std::string_view title() const noexcept override { return "Audio Mixer"; }
    void draw(PanelContext& context) override {
        const auto dpi = context.ui().dpi;
        ui::ScopedStyle style;
        if (session_.playing()) style.variable(ImGuiStyleVar_Alpha,1.F);
        ImGui::SetNextWindowSize({1100*dpi,700*dpi},ImGuiCond_FirstUseEver);
        ui::WindowScope dock("Audio Mixer###audio-mixer",session_.workspace().open("audio-mixer"));
        if (!dock) return;
        auto& mixer = session_.documentService<MixerSession>();
        if (state_.document!=session_.context().documentId()) {
            state_ = {};
            state_.document = session_.context().documentId();
        }
        PanelFrame frame{session_,mixer,state_,context.ui(),dpi};
        if (!state_.expanded) { frame.draw(); return; }
        const auto* area = ImGui::GetMainViewport();
        const float top = session_.playing() ? area->WorkSize.y*.62F : 72*dpi;
        ImGui::SetNextWindowPos({area->WorkPos.x+18*dpi,area->WorkPos.y+top});
        ImGui::SetNextWindowSize({area->WorkSize.x-36*dpi,area->WorkSize.y-top-18*dpi});
        ui::WindowScope desk("Audio Mixer###audio-mixer-desk",&state_.expanded,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) frame.draw();
        if (!state_.expanded) mixer.deck.listen(false,false);
    }
private:
    EditorSession& session_;
    PanelState state_;
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session) { return std::make_unique<Panel>(session); }

bool PanelFrame::button(const char* label,const std::string& id,Style style,bool disabled,bool selected,float width) {
    ImGui::PushID(id.c_str());
    const bool result = ui::button(label,{style,selected,disabled,{},ImVec2{width,0}});
    observe(id);
    ImGui::PopID();
    return result;
}

bool PanelFrame::run(const std::string& action,Json args,const std::string& merge) {
    const auto result = session.edit(action,std::move(args),merge);
    state.receipt.clear();
    if (!result) {
        state.error = result.diagnostics.empty() ? "操作失败" : result.diagnostics.front().value("message","操作失败");
        return false;
    }
    state.error.clear();
    return true;
}

void PanelFrame::audition() {
    if (mixer.deck.listening()) {
        if (button("关闭设备试听","device",Style::Danger)) run("mixer.listen",{{"device",false}});
    } else if (button("设备试听…","device",Style::Default,!mixer.deck.running())) ImGui::OpenPopup("物理试听");
    if (ImGui::BeginPopup("物理试听")) {
        ImGui::TextColored(theme.warning,"将在当前默认输出设备上播放声音");
        ImGui::TextUnformatted("试听最多 5 秒。设备支路额外衰减，预设与电平读数保持不变。");
        ImGui::TextUnformatted("请先确认耳机或扬声器音量合适。");
        if (button("确认试听 5 秒","confirmDevice",Style::Primary)) {
            run("mixer.listen",{{"device",true},{"confirm",true}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("保持无声回环","cancelDevice")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void PanelFrame::toolbar() {
    const auto& deck = mixer.deck;
    const auto transport = [&](const char* action) { run("mixer.transport",{{"action",action}}); };
    if (button(state.expanded ? "返回停靠" : "展开混音器","expand",Style::Toolbar)) state.expanded = !state.expanded;
    if (ImGui::GetContentRegionAvail().x>260*dpi) ImGui::SameLine();
    if (button(deck.running() ? "暂停回环" : deck.paused() ? "继续回环" : "开始回环","play",Style::Primary,
               deck.tracks().empty())) transport(deck.running() ? "pause" : "play");
    ImGui::SameLine();
    if (button("停止","stop",Style::Default,!deck.running() && !deck.paused())) transport("stop");
    ImGui::SameLine();
    if (button("单步","step",Style::Default,deck.tracks().empty())) transport("step");
    if (ImGui::GetContentRegionAvail().x>210*dpi) ImGui::SameLine();
    if (button("清空声部","clear",Style::Default,deck.tracks().empty())) transport("clear");
    ImGui::SameLine(0,22*dpi);
    audition();
    if (ImGui::GetContentRegionAvail().x>420*dpi) {
        ImGui::SameLine(0,24*dpi);
        ImGui::TextColored(deck.listening() ? theme.warning : theme.accent,"%s    48 kHz    Stereo    %.2f s",
            deck.listening() ? "设备试听" : "无声回环",static_cast<double>(deck.frames())/48000.);
        ImGui::SameLine(0,20*dpi);
        ImGui::TextDisabled("%u / 24 声部",static_cast<unsigned>(deck.tracks().size()));
    }
    if (ImGui::GetContentRegionAvail().x>220*dpi) {
        ImGui::SameLine(0,30*dpi);
        if (button("撤销","undo",Style::Default,!session.context().canUndo())) run("history.undo");
        ImGui::SameLine();
        if (button("重做","redo",Style::Default,!session.context().canRedo())) run("history.redo");
        ImGui::SameLine();
        if (button("重置总线","reset")) run("mixer.reset");
    }
}

void PanelFrame::presets() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(mixer.preset.dirty(mixer.deck.settings()) ? "混音预设  *" : "混音预设");
    ImGui::SameLine(100*dpi);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x*.40F,165*dpi,500*dpi));
    ui::inputText("##path",mixer.presetPath);
    observe("path");
    ImGui::SameLine();
    if (button("保存预设","save",Style::Default,mixer.presetPath.empty()) && run("mixer.save",{{"path",mixer.presetPath}}))
        state.receipt = "已保存 "+mixer.preset.name();
    ImGui::SameLine();
    if (button("加载预设","load",Style::Default,mixer.presetPath.empty()) && run("mixer.load",{{"path",mixer.presetPath}}))
        state.receipt = "已加载 "+mixer.preset.name();
    if (!state.receipt.empty()) {
        ImGui::SameLine(0,20*dpi);
        ImGui::TextColored(theme.accent,"%s",state.receipt.c_str());
    }
}

void PanelFrame::draw() {
    mixer.visible = true;
    if (session.playing()) { scene(); return; }
    toolbar();
    if (!state.error.empty() || !mixer.error.empty())
        ui::resultMessage(state.error.empty() ? mixer.error : state.error,true);
    const bool small = !state.expanded && (ImGui::GetContentRegionAvail().y<480*dpi ||
                                           ImGui::GetContentRegionAvail().x<1000*dpi);
    if (small) { compact(); return; }
    presets();
    ImGui::Separator();
    const auto space = ImGui::GetContentRegionAvail().y;
    const float area = std::max(305*dpi,space-std::clamp(space*.31F,160*dpi,285*dpi));
    {
        ui::ChildScope console("##buses",{0,area},0,ImGuiWindowFlags_HorizontalScrollbar);
        if (console) {
            const float width = std::max(158*dpi,
                std::floor((ImGui::GetContentRegionAvail().x-6*ImGui::GetStyle().ItemSpacing.x)/7.F));
            for (std::size_t i=0; i<buses.size(); ++i) {
                if (i) ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Border,state.route==i ? theme.accent : theme.border);
                {
                    ui::ChildScope channel(buses[i],{width,0},ImGuiChildFlags_Borders);
                    if (channel) strip(i);
                }
                ImGui::PopStyleColor();
            }
        }
    }
    ImGui::Spacing();
    routing();
    voices(false);
}
}

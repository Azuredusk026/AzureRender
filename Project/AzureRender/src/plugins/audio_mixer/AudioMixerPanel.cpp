#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include "runtime/AssetTypeRegistry.hpp"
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
        const auto label = std::string(ui::tr("Audio Mixer"));
        ui::WindowScope dock((label+"###audio-mixer").c_str(),session_.workspace().open("audio-mixer"));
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
        ui::WindowScope desk((label+"###audio-mixer-desk").c_str(),&state_.expanded,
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
    const bool result = ui::button(ui::tr(label),{style,selected,disabled,{},ImVec2{width,0}});
    observe(id);
    ImGui::PopID();
    return result;
}

bool PanelFrame::run(const std::string& action,Json args,const std::string& merge) {
    const auto result = session.edit(action,std::move(args),merge);
    state.receipt.clear();
    if (!result) {
        state.error = result.diagnostics.empty() ? "Mixer operation failed." : result.diagnostics.front().value("message","Mixer operation failed.");
        return false;
    }
    state.error.clear();
    return true;
}

void PanelFrame::audition() {
    if (mixer.deck.listening()) {
        if (button("Stop Monitoring","device",Style::Danger)) run("mixer.listen",{{"device",false}});
    } else if (button("Monitor…","device",Style::Default,!mixer.deck.running())) ImGui::OpenPopup("##device");
    ui::disabledHint(!mixer.deck.running(),ui::tr("Start silent playback before monitoring a device."));
    if (ImGui::BeginPopup("##device")) {
        ImGui::TextColored(theme.warning,"%s",ui::tr("This will play audio on your default output device."));
        ImGui::TextUnformatted(ui::tr("Monitoring lasts up to 5 seconds at reduced volume."));
        ImGui::TextUnformatted(ui::tr("Check the volume of your headphones or speakers first."));
        if (button("Monitor for 5 Seconds","confirmDevice",Style::Primary)) {
            run("mixer.listen",{{"device",true},{"confirm",true}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("Keep Silent","cancelDevice")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void PanelFrame::toolbar() {
    const auto& deck = mixer.deck;
    const auto transport = [&](const char* action) { run("mixer.transport",{{"action",action}}); };
    if (button(state.expanded ? "Dock" : "Expand","expand",Style::Toolbar)) state.expanded = !state.expanded;
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Resume")));
    if (button(deck.running() ? "Pause" : deck.paused() ? "Resume" : "Play","play",Style::Primary,
               deck.tracks().empty())) transport(deck.running() ? "pause" : "play");
    ui::disabledHint(deck.tracks().empty(),ui::tr("Add an AudioClip or an Audio Source to preview the mix."));
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Stop")));
    if (button("Stop","stop",Style::Default,!deck.running() && !deck.paused())) transport("stop");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Step")));
    if (button("Step","step",Style::Default,deck.tracks().empty())) transport("step");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Clear Voices")));
    if (button("Clear Voices","clear",Style::Default,deck.tracks().empty())) transport("clear");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Stop Monitoring")));
    audition();
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Undo")));
    if (button("Undo","undo",Style::Default,!session.context().canUndo())) run("history.undo");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Redo")));
    if (button("Redo","redo",Style::Default,!session.context().canRedo())) run("history.redo");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Reset All")));
    if (button("Reset All","reset")) run("mixer.reset");
    ui::nextToolbarItem(255*dpi);
    ImGui::TextColored(deck.listening() ? theme.warning : theme.accent,ui::tr("%s   48 kHz Stereo   %.2f s   %u / 24"),
        ui::tr(deck.listening() ? "Monitoring" : "Silent"),static_cast<double>(deck.frames())/48000.,
        static_cast<unsigned>(deck.tracks().size()));
}

void PanelFrame::refreshAssets() {
    const auto& database = session.context().assets();
    if (state.assetVersion == database.version() && state.assetVersion) return;
    state.clips.clear();
    state.presets.clear();
    for (const auto& [id,record] : database.records()) {
        if (assetTypeRegistry().matches(record.path,{"audio"})) state.clips.push_back(record.virtualPath);
        else if (const auto* editor = session.assetEditors().find("unknown",record.virtualPath);
                 editor && editor->openOperation=="mixer.load")
            state.presets.emplace_back(record.virtualPath,id);
    }
    std::sort(state.clips.begin(),state.clips.end());
    std::sort(state.presets.begin(),state.presets.end());
    if (std::find(state.clips.begin(),state.clips.end(),state.asset)==state.clips.end())
        state.asset = state.clips.empty() ? "" : state.clips.front();
    state.assetVersion = database.version();
}

void PanelFrame::presets() {
    const auto& active = mixer.preset.name();
    const bool dirty = mixer.dirty();
    const bool unbound = active.empty();
    ui::AssetBindingAction action;
    {
        ui::ScopedDisabled blank(unbound,ui::tr("Choose an existing preset or use Create Preset to save this mix."));
        action = ui::assetBindingBar({unbound ? ui::tr("No preset loaded") : active,{},dirty,{}});
        if (!unbound) observe("save");
    }
    const auto locate = [&](const std::string& path) {
        return std::find_if(state.presets.begin(),state.presets.end(),[&](const auto& item){return item.first==path;});
    };
    if (action==ui::AssetBindingAction::Ping) {
        const auto current = locate(active);
        if (current==state.presets.end()) state.error = ui::tr("The active preset is missing from the Project.");
        else run("reference.reveal",{{"kind","asset"},{"id",current->second}});
    }
    if (action==ui::AssetBindingAction::Save) run("mixer.save");
    auto current = locate(active.empty() ? "assets:/Mix.azuremix" : active);
    if (active.empty() && current==state.presets.end()) current = state.presets.begin();
    const char* preview = current==state.presets.end() ? ui::tr("Choose an Audio Mixer Preset…") : current->first.c_str();
    ImGui::SetNextItemWidth(std::min(420*dpi,std::max(1.F,ImGui::GetContentRegionAvail().x*.55F)));
    const bool opened = ImGui::BeginCombo("##preset",preview);
    observe("preset");
    if (opened) {
        if (ImGui::IsWindowAppearing()) state.filter.Clear();
        ui::searchField("##filter",ui::tr("Search presets"),state.filter);
        bool any = false;
        for (const auto& [path,id] : state.presets) {
            if (!state.filter.PassFilter(path.c_str())) continue;
            any = true;
            if (ImGui::Selectable(path.c_str(),path==active) && path!=active)
                run("mixer.load",{{"asset",id}});
            observe("preset."+path);
        }
        if (!any) ImGui::TextDisabled("%s",ui::tr("No matching presets in this project."));
        ImGui::EndCombo();
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Reload")));
    if (button(unbound ? "Load" : "Reload","load",Style::Default,current==state.presets.end())) {
        if (unbound) run("mixer.load",{{"asset",current->second}});
        else run("mixer.load",{{"path",active}});
    }
    if (!unbound && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s",ui::tr("Reload the saved mix. Use Undo to restore your changes."));
    const char* label = unbound ? "Create Preset" : "Save as New";
    ui::nextToolbarItem(ui::buttonWidth(ui::tr(label)));
    if (button(label,unbound ? "save" : "copy",unbound ? Style::Primary : Style::Default))
        run("mixer.save",{{"copy",!unbound}});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",ui::tr("Save the current mix to a new .azuremix asset."));
    if (!unbound || dirty) {
        ui::nextToolbarItem(132*dpi);
        const bool missing = !unbound && current==state.presets.end();
        ImGui::TextColored(missing || dirty ? theme.warning : theme.muted,"%s",
            ui::tr(missing ? "Missing preset" : dirty ? "Unsaved changes" : "Saved"));
    }
    if (!state.receipt.empty()) {
        ui::nextToolbarItem(ImGui::CalcTextSize(state.receipt.c_str()).x);
        ImGui::TextColored(theme.accent,"%s",state.receipt.c_str());
    }
}

void PanelFrame::draw() {
    mixer.visible = true;
    if (session.playing()) { scene(); return; }
    refreshAssets();
    presets();
    toolbar();
    if (!state.error.empty() || !mixer.error.empty())
        ui::resultMessage(ui::tr((state.error.empty() ? mixer.error : state.error).c_str()),true);
    const bool small = !state.expanded && (ImGui::GetContentRegionAvail().y<420*dpi ||
                                           ImGui::GetContentRegionAvail().x<1000*dpi);
    ImGui::Separator();
    if (small) compact();
    else {
        const auto space = ImGui::GetContentRegionAvail().y;
        const float area = std::max(305*dpi,space-std::clamp(space*.31F,170*dpi,285*dpi));
        ui::ChildScope console("##buses",{0,area},0,ImGuiWindowFlags_HorizontalScrollbar);
        if (console) {
            const float width = std::max(142*dpi,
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

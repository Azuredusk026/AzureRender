#include "MixerPanel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "ui/UiScopes.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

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

bool PanelFrame::button(const char* label,const std::string& id,const char* help,Style style,
                        bool disabled,bool selected,float width) {
    ui::ScopedId scope(id.c_str());
    const bool result = ui::button(ui::tr(label),{style,selected,disabled,help,{width,0}});
    observe(id);
    return result;
}

bool PanelFrame::menuItem(const char* label,const std::string& id,const char* help,bool enabled,bool selected) const {
    const bool chosen = ImGui::MenuItem(ui::tr(label),nullptr,selected,enabled);
    observe(id);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",help);
    return chosen;
}

bool PanelFrame::run(const std::string& action,Json args,const std::string& merge) {
    const auto result = session.edit(action,std::move(args),merge);
    state.receipt.clear();
    if (!result) {
        const std::string fallback = caption("Mixer operation failed.","混音操作失敗。");
        state.error = result.diagnostics.empty() ? fallback : result.diagnostics.front().value("message",fallback);
        return false;
    }
    state.error.clear();
    return true;
}

void PanelFrame::monitorConfirmation() {
    if (!ImGui::BeginPopup("##device")) return;
    ImGui::TextColored(theme.warning,"%s",caption("This will play audio on your default output device.",
                                               "將透過預設輸出裝置播放音訊。"));
    ImGui::TextUnformatted(caption("Monitoring lasts up to 5 seconds at reduced volume.",
                                   "將降低音量，試聽時間最多為 5 秒。"));
    ImGui::TextUnformatted(caption("Check the volume of your headphones or speakers first.",
                                   "請先確認耳機或喇叭的音量。"));
    if (button(caption("Monitor for 5 Seconds","試聽 5 秒"),"confirmDevice",
               caption("Play the current mix through the default device.","透過預設裝置試聽目前的混音。"),
               Style::Primary)) {
        run("mixer.listen",{{"device",true},{"confirm",true}});
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (button(caption("Keep Silent","保持靜音"),"cancelDevice",
               caption("Continue previewing without device output.","繼續預覽，不輸出至裝置。")))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void PanelFrame::expandItem() {
    const char* help = state.expanded ? caption("Return the mixer to its dock.","將混音器移回停駐面板。") :
        caption("Open a large mixer with individual channel strips.","展開混音器以顯示每個聲道的完整控制項。");
    if (menuItem(state.expanded ? caption("Dock","停駐") : ui::tr("Expand"),"expand",help))
        state.expanded = !state.expanded;
}

void PanelFrame::toolbar() {
    const auto& deck = mixer.deck;
    const bool empty = deck.tracks().empty(), stopped = !deck.running() && !deck.paused();
    const bool listening = deck.listening();
    const char* addFirst = caption("Add an AudioClip or an Audio Source to preview the mix.",
                                   "請先加入音訊片段或音訊來源以預覽混音。");
    struct Tool {
        const char *label, *id, *action, *help;
        Style style;
        bool disabled;
    };
    const std::array<Tool,4> tools{{
        {ui::tr(deck.running() ? "Pause" : deck.paused() ? "Resume" : "Play"),"play",deck.running() ? "pause" : "play",
         empty ? addFirst : deck.running() ? caption("Pause the preview at the current position.","在目前位置暫停預覽。") :
         caption("Preview the mix silently. Use Monitor to hear it.","靜音預覽混音。按「監聽」可聽取聲音。"),Style::Primary,empty},
        {ui::tr("Stop"),"stop","stop",stopped ? caption("Playback is already stopped.","播放已停止。") :
         caption("Stop playback and reset all meters.","停止播放並重設所有電平表。"),Style::Toolbar,stopped},
        {ui::tr("Step"),"step","step",empty ? addFirst :
         caption("Advance 800 audio frames, then pause.","前進 800 個音訊影格後暫停。"),Style::Toolbar,empty},
        {listening ? caption("Stop Monitoring","停止監聽") : caption("Monitor","監聽"),"device",nullptr,
         !deck.running() ? caption("Start silent playback before monitoring a device.","請先啟動靜音預覽，再監聽裝置。") :
         listening ? caption("Turn off device output and keep previewing.","停止裝置輸出並繼續預覽。") :
         caption("Confirm a five-second preview on the default device.","確認後，使用預設裝置試聽五秒。"),
         listening ? Style::Danger : Style::Toolbar,!deck.running()}
    }};
    bool monitor = false, choose = false;
    const auto activate = [&](const Tool& tool) {
        if (tool.action) run("mixer.transport",{{"action",tool.action}});
        else if (listening) run("mixer.listen",{{"device",false}});
        else monitor = true;
    };
    if (ui::beginToolbarStrip("##transport")) {
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float start = ImGui::GetCursorPosX();
        const float moreX = start + std::max(0.F,ImGui::GetContentRegionAvail().x-1.2F*ImGui::GetFrameHeight());
        const float playWidth = std::max({ui::buttonWidth(ui::tr("Play")),ui::buttonWidth(ui::tr("Pause")),
                                          ui::buttonWidth(ui::tr("Resume"))});
        std::size_t shown = 0;
        float next = start;
        for (const auto& tool : tools) {
            const bool divider = !tool.action && shown;
            const float width = shown ? ui::buttonWidth(tool.label) : playWidth;
            next += width + gap + (divider ? 1.F+gap : 0.F);
            if (next>moreX) break;
            if (divider) ui::toolbarSeparator();
            else if (shown) ImGui::SameLine();
            if (button(tool.label,tool.id,tool.help,tool.style,tool.disabled,false,width)) activate(tool);
            ++shown;
        }
        if (shown==tools.size()) {
            char info[128];
            std::snprintf(info,sizeof info,caption("%s   %.2f s   %u / 24 voices","%s   %.2f 秒   %u / 24 個聲部"),
                listening ? caption("Monitoring","監聽中") : caption("Silent","靜音"),
                static_cast<double>(deck.frames())/48000.,static_cast<unsigned>(deck.tracks().size()));
            const float infoWidth = ImGui::CalcTextSize(info).x + 3*gap;
            const float receiptWidth = ImGui::CalcTextSize(state.receipt.c_str()).x + 3*gap;
            const bool showReceipt = !state.receipt.empty() && next+receiptWidth<=moreX;
            if (next+infoWidth+(showReceipt ? receiptWidth : 0.F)<=moreX) {
                ImGui::SameLine(0,3*gap);
                ImGui::TextColored(listening ? theme.warning : theme.muted,"%s",info);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",caption("48 kHz stereo preview.","48 kHz 立體聲預覽。"));
            }
            if (showReceipt) {
                ImGui::SameLine(0,3*gap);
                ImGui::TextColored(theme.muted,"%s",state.receipt.c_str());
            }
        }
        if (shown) ImGui::SameLine();
        ImGui::SetCursorPosX(moreX);
        ui::toolbarOverflowMenu("##more",[&] {
            for (auto i=shown; i<tools.size(); ++i) {
                const auto& tool = tools[i];
                if (menuItem(tool.label,tool.id,tool.help,!tool.disabled)) activate(tool);
            }
            choose = presetMenu();
            ImGui::SeparatorText(ui::tr("Edit"));
            const bool undo = session.context().canUndo(), redo = session.context().canRedo();
            if (menuItem("Undo","undo",undo ? caption("Undo the last edit.","復原上一次編輯。") :
                         caption("There are no edits to undo.","沒有可復原的編輯。"),undo)) run("history.undo");
            if (menuItem("Redo","redo",redo ? caption("Restore the last undone edit.","重做上一次復原的編輯。") :
                         caption("There are no edits to redo.","沒有可重做的編輯。"),redo)) run("history.redo");
            if (menuItem("Clear","clear",empty ? caption("There are no preview voices to remove.","沒有可移除的預覽聲部。") :
                         caption("Stop playback and remove all preview voices.","停止播放並移除所有預覽聲部。"),!empty))
                run("mixer.transport",{{"action","clear"}});
            if (menuItem(caption("Reset All","全部重設"),"reset",
                         caption("Reset all buses to their defaults. Keep the preview clips.","還原所有匯流排的預設值，保留預覽片段。")) &&
                run("mixer.reset")) state.receipt = caption("All buses reset.","已重設所有匯流排。");
            ImGui::Separator();
            expandItem();

            // Keep tall menus on screen after their contents have been measured.
            const auto* popupWork = ImGui::GetWindowViewport();
            const auto popupPos = ImGui::GetWindowPos();
            const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
            const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
            if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
        },caption("Presets, editing and mixer view","預設集、編輯與混音器檢視"));
        observe("overflow");
    }
    ui::endToolbarStrip();
    observe("toolbar");
    // Popups opened from the overflow menu must belong to the panel. The menu
    // and its ID stack disappear as soon as the user chooses an item.
    if (monitor) ImGui::OpenPopup("##device");
    if (choose) ImGui::OpenPopup("##picker");
    monitorConfirmation();
    presetPicker();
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

void PanelFrame::binding() {
    const auto& active = mixer.preset.name();
    const bool unbound = active.empty();
    const auto current = std::find_if(state.presets.begin(),state.presets.end(),
                                      [&](const auto& item) { return item.first==active; });
    const bool missing = !unbound && current==state.presets.end();
    const auto name = unbound ? caption("No preset loaded","未載入預設集") :
                      missing ? caption("Missing preset · ","找不到預設集 · ")+active : active;
    ui::ScopedDisabled blank(unbound,caption("Use the mixer menu to load or create a preset.",
                                             "請從混音器選單載入或建立預設集。"));
    const auto action = ui::assetBindingBar({name,{},mixer.dirty(),{}});
    if (!unbound) observe("save");
    if (action==ui::AssetBindingAction::Ping) {
        if (missing) state.error = caption("The active preset is missing from the Project.","專案中找不到目前的預設集。");
        else run("reference.reveal",{{"kind","asset"},{"id",current->second}});
    }
    if (action==ui::AssetBindingAction::Save && run("mixer.save"))
        state.receipt = caption("Preset saved.","已儲存預設集。");
}

bool PanelFrame::presetMenu() {
    ImGui::SeparatorText(caption("Presets","預設集"));
    const auto& active = mixer.preset.name();
    const bool unbound = active.empty();
    const auto& list = state.presets;
    auto current = std::find_if(list.begin(),list.end(),[&](const auto& item) {
        return item.first==(unbound ? "assets:/Mix.azuremix" : active);
    });
    if (unbound && current==list.end()) current = list.begin();
    const bool dirty = mixer.dirty();
    const char* create = caption("Create a preset first.","請先建立預設集。");
    const char* save = caption("Save the current mix before opening another preset.","請先儲存目前的混音，再開啟其他預設集。");
    const bool canLoad = current!=list.end() && (!unbound || !dirty);
    const auto load = !unbound ? std::string(caption("Reload the saved mix. Use Undo to restore your changes.",
                                                     "重新載入磁碟上的混音。可按「復原」還原變更。")) :
                      canLoad ? caption("Load ","載入 ")+current->first : std::string(dirty ? save : create);
    if (menuItem(unbound ? caption("Load","載入") : ui::tr("Reload"),"load",
                 !unbound && !canLoad ? caption("The current preset is missing.","找不到目前的預設集。") : load.c_str(),canLoad)) {
        if (unbound) run("mixer.load",{{"asset",current->second}});
        else run("mixer.load",{{"path",active}});
    }
    const bool choose = menuItem(caption("Choose Preset…","選擇預設集…"),"preset",
        dirty ? save : list.empty() ? create : caption("Search all mixer presets in this project.","搜尋專案中的混音預設集。"),
        !dirty && !list.empty());
    if (menuItem(caption("Create Preset","建立預設集"),unbound ? "save" : "copy",
                 caption("Save the current mix in a new .azuremix file.","將目前的混音另存為新的 .azuremix 檔案。")) &&
        run("mixer.save",{{"copy",!unbound}})) state.receipt = caption("Preset created.","已建立預設集。");
    return choose;
}

void PanelFrame::presetPicker() {
    if (!ImGui::BeginPopup("##picker")) return;
    if (ImGui::IsWindowAppearing()) {
        state.filter.Clear();
        ImGui::SetKeyboardFocusHere();
    }
    const float width = std::min(380*dpi,ImGui::GetMainViewport()->WorkSize.x*.85F);
    ui::searchField("##filter",caption("Search presets…","搜尋預設集…"),state.filter,width);
    observe("preset.search");
    const float rows = static_cast<float>(std::clamp<std::size_t>(state.presets.size(),2,10));
    {
        ui::ChildScope items("##presets",{width,rows*ImGui::GetTextLineHeightWithSpacing()});
        if (items) {
            bool any = false;
            for (const auto& [path,id] : state.presets) {
                if (!state.filter.PassFilter(path.c_str())) continue;
                any = true;
                const bool selected = path==mixer.preset.name();
                if (ImGui::Selectable(path.c_str(),selected)) {
                    if (!selected) run("mixer.load",{{"asset",id}});
                    ImGui::CloseCurrentPopup();
                }
                observe("preset."+path);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",path.c_str());
            }
            if (!any) ImGui::TextDisabled("%s",caption("No matching presets.","沒有符合的預設集。"));
        }
    }
    ImGui::EndPopup();
}

void PanelFrame::draw() {
    mixer.visible = true;
    refreshAssets();
    {
        ui::ScopedDisabled play(session.playing(),caption("Stop Play mode to edit this mix.","請先停止播放模式，再編輯混音。"));
        binding();
    }
    if (session.playing()) { scene(); return; }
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
            const float width = std::max(166*dpi,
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
